/**
 * @file test_skin_catalog.c
 * @brief Unit tests for skin_catalog: name validation, SET_SKIN argument
 *        decoding, path resolution, .active persistence and boot selection.
 *
 * The filesystem tests build a throwaway skins root under the working
 * directory (ctest runs them from the build tree), recreated for every test.
 */

#include "skin_catalog.h"
#include "unity.h"
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef _WIN32
#include <direct.h>
#define make_dir(p) _mkdir(p)
#else
#define make_dir(p) mkdir((p), 0755)
#endif

#define ROOT "skin_catalog_fixture"

/* ── Fixture helpers ────────────────────────────────────────────────────── */

static void remove_tree(const char *path) {
	DIR *dir = opendir(path);
	if (!dir) {
		unlink(path);
		return;
	}
	struct dirent *entry;
	while ((entry = readdir(dir)) != NULL) {
		if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
			continue;
		}
		char child[512];
		snprintf(child, sizeof(child), "%s/%s", path, entry->d_name);
		struct stat st;
		if (stat(child, &st) == 0 && S_ISDIR(st.st_mode)) {
			remove_tree(child);
		} else {
			unlink(child);
		}
	}
	closedir(dir);
	rmdir(path);
}

static void write_file(const char *path, const char *contents) {
	FILE *f = fopen(path, "wb");
	TEST_ASSERT_NOT_NULL_MESSAGE(f, path);
	fputs(contents, f);
	fclose(f);
}

/** Create ROOT/<name>/, with a skin.json unless @p with_json is false. */
static void make_skin(const char *name, bool with_json) {
	char path[256];
	snprintf(path, sizeof(path), ROOT "/%s", name);
	make_dir(path);
	if (with_json) {
		snprintf(path, sizeof(path), ROOT "/%s/skin.json", name);
		write_file(path, "{}");
	}
}

static void write_active(const char *contents) { write_file(ROOT "/" SKIN_CATALOG_ACTIVE_FILE, contents); }

static bool file_exists(const char *path) {
	struct stat st;
	return stat(path, &st) == 0;
}

void setUp(void) {
	remove_tree(ROOT);
	make_dir(ROOT);
}

void tearDown(void) { remove_tree(ROOT); }

/* ── skin_catalog_name_valid ────────────────────────────────────────────── */

void test_name_valid_accepts_ordinary_names(void) {
	TEST_ASSERT_TRUE(skin_catalog_name_valid("default"));
	TEST_ASSERT_TRUE(skin_catalog_name_valid("test_skin"));
	TEST_ASSERT_TRUE(skin_catalog_name_valid("GT3-Dark.v2"));
	TEST_ASSERT_TRUE(skin_catalog_name_valid("my skin"));
	TEST_ASSERT_TRUE(skin_catalog_name_valid("a"));
}

void test_name_valid_accepts_exactly_max_length(void) {
	char name[SKIN_CATALOG_NAME_MAX + 1];
	memset(name, 'a', SKIN_CATALOG_NAME_MAX);
	name[SKIN_CATALOG_NAME_MAX] = '\0';
	TEST_ASSERT_TRUE(skin_catalog_name_valid(name));
}

void test_name_valid_rejects_over_max_length(void) {
	char name[SKIN_CATALOG_NAME_MAX + 2];
	memset(name, 'a', SKIN_CATALOG_NAME_MAX + 1);
	name[SKIN_CATALOG_NAME_MAX + 1] = '\0';
	TEST_ASSERT_FALSE(skin_catalog_name_valid(name));
}

void test_name_valid_rejects_null_and_empty(void) {
	TEST_ASSERT_FALSE(skin_catalog_name_valid(NULL));
	TEST_ASSERT_FALSE(skin_catalog_name_valid(""));
}

/* The traversal cases: the name comes off the wire and is joined onto a path. */
void test_name_valid_rejects_traversal_and_separators(void) {
	TEST_ASSERT_FALSE(skin_catalog_name_valid("."));
	TEST_ASSERT_FALSE(skin_catalog_name_valid(".."));
	TEST_ASSERT_FALSE(skin_catalog_name_valid("../../etc"));
	TEST_ASSERT_FALSE(skin_catalog_name_valid("a/b"));
	TEST_ASSERT_FALSE(skin_catalog_name_valid("a\\b"));
	TEST_ASSERT_FALSE(skin_catalog_name_valid("/sdcard"));
}

void test_name_valid_rejects_hidden_entries(void) {
	TEST_ASSERT_FALSE(skin_catalog_name_valid(".hidden"));
	TEST_ASSERT_FALSE(skin_catalog_name_valid(SKIN_CATALOG_ACTIVE_FILE));
}

void test_name_valid_rejects_control_and_non_ascii(void) {
	TEST_ASSERT_FALSE(skin_catalog_name_valid("a\x01"));
	TEST_ASSERT_FALSE(skin_catalog_name_valid("tab\there"));
	TEST_ASSERT_FALSE(skin_catalog_name_valid("line\n"));
	TEST_ASSERT_FALSE(skin_catalog_name_valid("espa\xC3\xB1ol")); /* "español" in UTF-8 */
	TEST_ASSERT_FALSE(skin_catalog_name_valid("a:b"));
	TEST_ASSERT_FALSE(skin_catalog_name_valid("a*"));
}

/* FAT strips these, so the name would not match the directory it opens. */
void test_name_valid_rejects_fat_stripped_edges(void) {
	TEST_ASSERT_FALSE(skin_catalog_name_valid("dark "));
	TEST_ASSERT_FALSE(skin_catalog_name_valid(" dark"));
	TEST_ASSERT_FALSE(skin_catalog_name_valid("dark."));
	TEST_ASSERT_TRUE(skin_catalog_name_valid("dark.v2"));
}

/* ── skin_catalog_name_from_args ────────────────────────────────────────── */

void test_args_nul_padded_32(void) {
	uint8_t args[32] = {0};
	memcpy(args, "dark", 4);
	char out[SKIN_CATALOG_NAME_MAX + 1];
	TEST_ASSERT_EQUAL(ESP_OK, skin_catalog_name_from_args(args, sizeof(args), out));
	TEST_ASSERT_EQUAL_STRING("dark", out);
}

void test_args_exact_length(void) {
	const uint8_t args[] = {'d', 'a', 'r', 'k'};
	char out[SKIN_CATALOG_NAME_MAX + 1];
	TEST_ASSERT_EQUAL(ESP_OK, skin_catalog_name_from_args(args, sizeof(args), out));
	TEST_ASSERT_EQUAL_STRING("dark", out);
}

/* A full 32-byte name leaves no room for a NUL; LEN alone bounds it. */
void test_args_full_width_without_nul(void) {
	uint8_t args[SKIN_CATALOG_NAME_MAX];
	memset(args, 'z', sizeof(args));
	char out[SKIN_CATALOG_NAME_MAX + 1];
	TEST_ASSERT_EQUAL(ESP_OK, skin_catalog_name_from_args(args, sizeof(args), out));
	TEST_ASSERT_EQUAL_size_t(SKIN_CATALOG_NAME_MAX, strlen(out));
}

void test_args_zero_length(void) {
	uint8_t args[1] = {'a'};
	char out[SKIN_CATALOG_NAME_MAX + 1];
	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_SIZE, skin_catalog_name_from_args(args, 0, out));
}

void test_args_all_nul(void) {
	uint8_t args[32] = {0};
	char out[SKIN_CATALOG_NAME_MAX + 1];
	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, skin_catalog_name_from_args(args, sizeof(args), out));
	TEST_ASSERT_EQUAL_STRING("", out);
}

/* TELEM_CMD_MAX_ARGS is 40, so the wire can carry a longer name than a skin
 * may have; it must be refused, not truncated into some other valid name. */
void test_args_longer_than_max(void) {
	uint8_t args[40];
	memset(args, 'a', sizeof(args));
	args[35] = '\0';
	char out[SKIN_CATALOG_NAME_MAX + 1];
	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_SIZE, skin_catalog_name_from_args(args, sizeof(args), out));
}

void test_args_invalid_name(void) {
	const uint8_t args[] = {'.', '.', '/', 'x'};
	char out[SKIN_CATALOG_NAME_MAX + 1];
	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, skin_catalog_name_from_args(args, sizeof(args), out));
	TEST_ASSERT_EQUAL_STRING("", out);
}

void test_args_null_pointers(void) {
	uint8_t args[4] = {'d', 'a', 'r', 'k'};
	char out[SKIN_CATALOG_NAME_MAX + 1];
	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, skin_catalog_name_from_args(NULL, 4, out));
	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, skin_catalog_name_from_args(args, 4, NULL));
}

/* ── skin_catalog_resolve ───────────────────────────────────────────────── */

void test_resolve_joins_root_and_name(void) {
	char out[128];
	TEST_ASSERT_EQUAL(ESP_OK, skin_catalog_resolve("/sdcard/skins", "dark", out, sizeof(out)));
	TEST_ASSERT_EQUAL_STRING("/sdcard/skins/dark", out);
}

void test_resolve_root_with_trailing_slash(void) {
	char out[128];
	TEST_ASSERT_EQUAL(ESP_OK, skin_catalog_resolve("./assets/", "dark", out, sizeof(out)));
	TEST_ASSERT_EQUAL_STRING("./assets/dark", out);
}

/* "/r/dark" is 7 chars: fits in 8 bytes, not in 7. */
void test_resolve_exact_fit_and_truncation(void) {
	char out[8];
	TEST_ASSERT_EQUAL(ESP_OK, skin_catalog_resolve("/r", "dark", out, 8));
	TEST_ASSERT_EQUAL_STRING("/r/dark", out);
	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_SIZE, skin_catalog_resolve("/r", "dark", out, 7));
	TEST_ASSERT_EQUAL_STRING("", out);
}

/* ── basename ───────────────────────────────────────────────────────────── */

static const char *basename_of(const char *path) {
	static char out[SKIN_CATALOG_NAME_MAX + 1];
	memset(out, 'z', sizeof(out)); /* so a missing terminator shows */
	skin_catalog_basename(path, out);
	return out;
}

void test_basename_splits_on_either_separator(void) {
	TEST_ASSERT_EQUAL_STRING("dark", basename_of("/sdcard/skins/dark"));
	TEST_ASSERT_EQUAL_STRING("dark", basename_of("C:\\skins\\dark"));
	TEST_ASSERT_EQUAL_STRING("dark", basename_of("C:\\skins/x\\dark"));
}

void test_basename_ignores_trailing_separators(void) {
	TEST_ASSERT_EQUAL_STRING("dark", basename_of("./assets/dark/"));
	TEST_ASSERT_EQUAL_STRING("dark", basename_of("elsewhere\\dark\\\\"));
}

void test_basename_of_bare_empty_and_root(void) {
	TEST_ASSERT_EQUAL_STRING("dark", basename_of("dark"));
	TEST_ASSERT_EQUAL_STRING("", basename_of(""));
	TEST_ASSERT_EQUAL_STRING("", basename_of(NULL));
	TEST_ASSERT_EQUAL_STRING("", basename_of("/"));
}

void test_basename_truncates_to_name_max(void) {
	char path[SKIN_CATALOG_NAME_MAX + 16];
	/* Every byte before the terminator is set: the gap left here before read
	 * uninitialized stack, and a stray separator in it shortened the name. */
	memcpy(path, "r/", 2);
	memset(path + 2, 'n', sizeof(path) - 3);
	path[sizeof(path) - 1] = '\0';
	const char *name = basename_of(path);
	TEST_ASSERT_EQUAL_size_t(SKIN_CATALOG_NAME_MAX, strlen(name));
	TEST_ASSERT_EACH_EQUAL_CHAR('n', name, SKIN_CATALOG_NAME_MAX);
}

void test_resolve_rejects_bad_input(void) {
	char out[128];
	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, skin_catalog_resolve("/sdcard/skins", "../x", out, sizeof(out)));
	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, skin_catalog_resolve("", "dark", out, sizeof(out)));
	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, skin_catalog_resolve(NULL, "dark", out, sizeof(out)));
	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, skin_catalog_resolve("/r", "dark", NULL, 0));
}

/* ── skin_catalog_exists ────────────────────────────────────────────────── */

void test_exists_requires_skin_json(void) {
	make_skin("good", true);
	make_skin("empty", false);
	TEST_ASSERT_TRUE(skin_catalog_exists(ROOT, "good"));
	TEST_ASSERT_FALSE(skin_catalog_exists(ROOT, "empty"));
	TEST_ASSERT_FALSE(skin_catalog_exists(ROOT, "missing"));
}

void test_exists_rejects_invalid_name(void) {
	make_skin("good", true);
	TEST_ASSERT_FALSE(skin_catalog_exists(ROOT "/good", ".."));
}

/* ── .active persistence ────────────────────────────────────────────────── */

void test_active_missing_file(void) {
	char out[SKIN_CATALOG_NAME_MAX + 1];
	TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, skin_catalog_read_active(ROOT, out));
}

void test_active_round_trip(void) {
	char out[SKIN_CATALOG_NAME_MAX + 1];
	TEST_ASSERT_EQUAL(ESP_OK, skin_catalog_write_active(ROOT, "dark"));
	TEST_ASSERT_EQUAL(ESP_OK, skin_catalog_read_active(ROOT, out));
	TEST_ASSERT_EQUAL_STRING("dark", out);
}

/* The second write has to replace the first; FatFS rename() will not. */
void test_active_overwrite(void) {
	char out[SKIN_CATALOG_NAME_MAX + 1];
	TEST_ASSERT_EQUAL(ESP_OK, skin_catalog_write_active(ROOT, "dark"));
	TEST_ASSERT_EQUAL(ESP_OK, skin_catalog_write_active(ROOT, "light"));
	TEST_ASSERT_EQUAL(ESP_OK, skin_catalog_read_active(ROOT, out));
	TEST_ASSERT_EQUAL_STRING("light", out);
	TEST_ASSERT_FALSE(file_exists(ROOT "/" SKIN_CATALOG_ACTIVE_FILE ".tmp"));
}

void test_active_write_rejects_invalid_name(void) {
	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, skin_catalog_write_active(ROOT, "../x"));
	TEST_ASSERT_FALSE(file_exists(ROOT "/" SKIN_CATALOG_ACTIVE_FILE));
}

void test_active_write_to_missing_root_fails(void) {
	TEST_ASSERT_EQUAL(ESP_FAIL, skin_catalog_write_active(ROOT "/nope", "dark"));
}

/* Hand-edited on a PC: CRLF, indentation, trailing blanks. */
void test_active_trims_whitespace(void) {
	char out[SKIN_CATALOG_NAME_MAX + 1];
	write_active("  dark \r\n\n");
	TEST_ASSERT_EQUAL(ESP_OK, skin_catalog_read_active(ROOT, out));
	TEST_ASSERT_EQUAL_STRING("dark", out);
}

void test_active_rejects_invalid_contents(void) {
	char out[SKIN_CATALOG_NAME_MAX + 1];
	write_active("../etc\n");
	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, skin_catalog_read_active(ROOT, out));
	write_active("\n");
	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, skin_catalog_read_active(ROOT, out));
}

/* Longer than the read buffer: must fail, not trim down to a valid prefix. */
void test_active_rejects_oversized_file(void) {
	char out[SKIN_CATALOG_NAME_MAX + 1];
	write_active("dark                                                            x\n");
	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_SIZE, skin_catalog_read_active(ROOT, out));
}

void test_active_rejects_name_over_max(void) {
	char out[SKIN_CATALOG_NAME_MAX + 1];
	write_active("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\n"); /* 34 chars */
	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_SIZE, skin_catalog_read_active(ROOT, out));
}

/* ── skin_catalog_select_boot ───────────────────────────────────────────── */

void test_boot_prefers_persisted(void) {
	make_skin("alpha", true);
	make_skin("dark", true);
	make_skin("test_skin", true);
	write_active("dark\n");
	char out[SKIN_CATALOG_NAME_MAX + 1];
	TEST_ASSERT_EQUAL(ESP_OK, skin_catalog_select_boot(ROOT, "test_skin", out));
	TEST_ASSERT_EQUAL_STRING("dark", out);
}

void test_boot_persisted_missing_falls_back_to_default(void) {
	make_skin("alpha", true);
	make_skin("test_skin", true);
	write_active("deleted\n");
	char out[SKIN_CATALOG_NAME_MAX + 1];
	TEST_ASSERT_EQUAL(ESP_OK, skin_catalog_select_boot(ROOT, "test_skin", out));
	TEST_ASSERT_EQUAL_STRING("test_skin", out);
}

void test_boot_corrupt_persisted_falls_back_to_default(void) {
	make_skin("test_skin", true);
	write_active("../../etc\n");
	char out[SKIN_CATALOG_NAME_MAX + 1];
	TEST_ASSERT_EQUAL(ESP_OK, skin_catalog_select_boot(ROOT, "test_skin", out));
	TEST_ASSERT_EQUAL_STRING("test_skin", out);
}

/* readdir() order is arbitrary; the pick must not be. Directories without a
 * skin.json, hidden entries and plain files do not count. */
void test_boot_first_alphabetical_valid_dir(void) {
	make_skin("zeta", true);
	make_skin("beta", true);
	make_skin("aaa_no_json", false);
	make_skin(".hidden", true);
	write_file(ROOT "/afile", "x");
	char out[SKIN_CATALOG_NAME_MAX + 1];
	TEST_ASSERT_EQUAL(ESP_OK, skin_catalog_select_boot(ROOT, "missing_default", out));
	TEST_ASSERT_EQUAL_STRING("beta", out);
}

void test_boot_null_default_scans(void) {
	make_skin("only", true);
	char out[SKIN_CATALOG_NAME_MAX + 1];
	TEST_ASSERT_EQUAL(ESP_OK, skin_catalog_select_boot(ROOT, NULL, out));
	TEST_ASSERT_EQUAL_STRING("only", out);
}

void test_boot_nothing_found(void) {
	make_skin("no_json", false);
	char out[SKIN_CATALOG_NAME_MAX + 1];
	TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, skin_catalog_select_boot(ROOT, "test_skin", out));
	TEST_ASSERT_EQUAL_STRING("", out);
}

void test_boot_missing_root(void) {
	char out[SKIN_CATALOG_NAME_MAX + 1];
	TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, skin_catalog_select_boot(ROOT "/nope", "test_skin", out));
}

int main(void) {
	UNITY_BEGIN();

	/* name validation */
	RUN_TEST(test_name_valid_accepts_ordinary_names);
	RUN_TEST(test_name_valid_accepts_exactly_max_length);
	RUN_TEST(test_name_valid_rejects_over_max_length);
	RUN_TEST(test_name_valid_rejects_null_and_empty);
	RUN_TEST(test_name_valid_rejects_traversal_and_separators);
	RUN_TEST(test_name_valid_rejects_hidden_entries);
	RUN_TEST(test_name_valid_rejects_control_and_non_ascii);
	RUN_TEST(test_name_valid_rejects_fat_stripped_edges);

	/* SET_SKIN argument decoding */
	RUN_TEST(test_args_nul_padded_32);
	RUN_TEST(test_args_exact_length);
	RUN_TEST(test_args_full_width_without_nul);
	RUN_TEST(test_args_zero_length);
	RUN_TEST(test_args_all_nul);
	RUN_TEST(test_args_longer_than_max);
	RUN_TEST(test_args_invalid_name);
	RUN_TEST(test_args_null_pointers);

	/* path resolution */
	RUN_TEST(test_resolve_joins_root_and_name);
	RUN_TEST(test_resolve_root_with_trailing_slash);
	RUN_TEST(test_resolve_exact_fit_and_truncation);
	RUN_TEST(test_resolve_rejects_bad_input);
	RUN_TEST(test_basename_splits_on_either_separator);
	RUN_TEST(test_basename_ignores_trailing_separators);
	RUN_TEST(test_basename_of_bare_empty_and_root);
	RUN_TEST(test_basename_truncates_to_name_max);
	RUN_TEST(test_exists_requires_skin_json);
	RUN_TEST(test_exists_rejects_invalid_name);

	/* .active persistence */
	RUN_TEST(test_active_missing_file);
	RUN_TEST(test_active_round_trip);
	RUN_TEST(test_active_overwrite);
	RUN_TEST(test_active_write_rejects_invalid_name);
	RUN_TEST(test_active_write_to_missing_root_fails);
	RUN_TEST(test_active_trims_whitespace);
	RUN_TEST(test_active_rejects_invalid_contents);
	RUN_TEST(test_active_rejects_oversized_file);
	RUN_TEST(test_active_rejects_name_over_max);

	/* boot selection */
	RUN_TEST(test_boot_prefers_persisted);
	RUN_TEST(test_boot_persisted_missing_falls_back_to_default);
	RUN_TEST(test_boot_corrupt_persisted_falls_back_to_default);
	RUN_TEST(test_boot_first_alphabetical_valid_dir);
	RUN_TEST(test_boot_null_default_scans);
	RUN_TEST(test_boot_nothing_found);
	RUN_TEST(test_boot_missing_root);

	return UNITY_END();
}
