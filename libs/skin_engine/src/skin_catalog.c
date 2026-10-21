#include "skin_catalog.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef ESP_PLATFORM
#include "esp_log.h"
#endif

static const char *TAG = "SKIN_CATALOG";

/* Scratch width for every path built here. skin_engine_t.skin_dir is 128, and
 * "<skin_dir>/skin.json" or "<root>/.active.tmp" only add a few bytes, so 256
 * leaves room without ever needing a heap buffer. */
#define CATALOG_PATH_MAX 256

static bool name_char_valid(char c) {
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '_' ||
		   c == '.' || c == '-';
}

bool skin_catalog_name_valid(const char *name) {
	if (!name || name[0] == '\0' || name[0] == '.' || name[0] == ' ') {
		return false;
	}

	size_t len = 0;
	for (; name[len] != '\0'; len++) {
		if (len >= SKIN_CATALOG_NAME_MAX || !name_char_valid(name[len])) {
			return false;
		}
	}

	/* FAT strips these, so the name would not be the directory it opens. */
	char last = name[len - 1];
	return last != ' ' && last != '.';
}

esp_err_t skin_catalog_name_from_args(const uint8_t *args, uint8_t arg_len, char out[SKIN_CATALOG_NAME_MAX + 1]) {
	if (!args || !out) {
		return ESP_ERR_INVALID_ARG;
	}
	out[0] = '\0';
	if (arg_len == 0) {
		return ESP_ERR_INVALID_SIZE;
	}

	size_t len = 0;
	while (len < arg_len && args[len] != '\0') {
		len++;
	}
	if (len == 0) {
		return ESP_ERR_INVALID_ARG;
	}
	if (len > SKIN_CATALOG_NAME_MAX) {
		return ESP_ERR_INVALID_SIZE;
	}

	memcpy(out, args, len);
	out[len] = '\0';
	if (!skin_catalog_name_valid(out)) {
		out[0] = '\0';
		return ESP_ERR_INVALID_ARG;
	}
	return ESP_OK;
}

esp_err_t skin_catalog_resolve(const char *root, const char *name, char *out, size_t out_len) {
	if (!root || root[0] == '\0' || !out || out_len == 0 || !skin_catalog_name_valid(name)) {
		return ESP_ERR_INVALID_ARG;
	}

	/* Tolerate a root given with a trailing slash ("./assets/") without
	 * producing "//" — harmless to open(), but it would defeat the plain
	 * strcmp() the engine uses to detect a switch to the skin already active. */
	size_t root_len = strlen(root);
	const char *sep = (root[root_len - 1] == '/') ? "" : "/";

	int n = snprintf(out, out_len, "%s%s%s", root, sep, name);
	if (n < 0 || (size_t)n >= out_len) {
		out[0] = '\0';
		return ESP_ERR_INVALID_SIZE;
	}
	return ESP_OK;
}

static bool is_separator(char c) { return c == '/' || c == '\\'; }

void skin_catalog_basename(const char *path, char out[SKIN_CATALOG_NAME_MAX + 1]) {
	size_t end = path ? strlen(path) : 0;
	while (end > 0 && is_separator(path[end - 1])) {
		end--;
	}
	size_t start = end;
	while (start > 0 && !is_separator(path[start - 1])) {
		start--;
	}
	size_t len = end - start;
	if (len > SKIN_CATALOG_NAME_MAX) {
		len = SKIN_CATALOG_NAME_MAX;
	}
	if (len > 0) {
		memcpy(out, path + start, len);
	}
	out[len] = '\0';
}

bool skin_catalog_exists(const char *root, const char *name) {
	char dir[CATALOG_PATH_MAX];
	if (skin_catalog_resolve(root, name, dir, sizeof(dir)) != ESP_OK) {
		return false;
	}

	char json_path[CATALOG_PATH_MAX];
	int n = snprintf(json_path, sizeof(json_path), "%s/skin.json", dir);
	if (n < 0 || (size_t)n >= sizeof(json_path)) {
		return false;
	}

	struct stat st;
	return stat(json_path, &st) == 0 && S_ISREG(st.st_mode);
}

/* "<root>/<file>", with the same truncation check as skin_catalog_resolve().
 * Separate because @p file is one of this module's own constants, not a skin
 * name, so it must not go through name validation (".active" would fail it). */
static bool build_file_path(const char *root, const char *file, char *out, size_t out_len) {
	if (!root || root[0] == '\0') {
		return false;
	}
	size_t root_len = strlen(root);
	const char *sep = (root[root_len - 1] == '/') ? "" : "/";
	int n = snprintf(out, out_len, "%s%s%s", root, sep, file);
	return n >= 0 && (size_t)n < out_len;
}

esp_err_t skin_catalog_read_active(const char *root, char out[SKIN_CATALOG_NAME_MAX + 1]) {
	if (!root || !out) {
		return ESP_ERR_INVALID_ARG;
	}
	out[0] = '\0';

	char path[CATALOG_PATH_MAX];
	if (!build_file_path(root, SKIN_CATALOG_ACTIVE_FILE, path, sizeof(path))) {
		return ESP_ERR_INVALID_SIZE;
	}

	FILE *f = fopen(path, "r");
	if (!f) {
		return ESP_ERR_NOT_FOUND;
	}

	/* Room for a max-length name plus a CRLF and slack for stray whitespace;
	 * anything that does not fit is not a name this module would have written.
	 * Checked explicitly: trimming a truncated read could otherwise leave a
	 * valid-looking prefix of a longer, invalid file. */
	char buf[SKIN_CATALOG_NAME_MAX + 8];
	size_t n = fread(buf, 1, sizeof(buf) - 1, f);
	bool overflow = (n == sizeof(buf) - 1) && fgetc(f) != EOF;
	fclose(f);
	if (overflow) {
		return ESP_ERR_INVALID_SIZE;
	}
	buf[n] = '\0';

	char *start = buf;
	while (*start == ' ' || *start == '\t' || *start == '\r' || *start == '\n') {
		start++;
	}
	size_t len = strlen(start);
	while (len > 0 && (start[len - 1] == ' ' || start[len - 1] == '\t' || start[len - 1] == '\r' ||
					   start[len - 1] == '\n')) {
		start[--len] = '\0';
	}

	if (len > SKIN_CATALOG_NAME_MAX) {
		return ESP_ERR_INVALID_SIZE;
	}
	if (!skin_catalog_name_valid(start)) {
		return ESP_ERR_INVALID_ARG;
	}
	memcpy(out, start, len + 1);
	return ESP_OK;
}

esp_err_t skin_catalog_write_active(const char *root, const char *name) {
	if (!root || !skin_catalog_name_valid(name)) {
		return ESP_ERR_INVALID_ARG;
	}

	char path[CATALOG_PATH_MAX];
	char tmp_path[CATALOG_PATH_MAX];
	if (!build_file_path(root, SKIN_CATALOG_ACTIVE_FILE, path, sizeof(path)) ||
		!build_file_path(root, SKIN_CATALOG_ACTIVE_FILE ".tmp", tmp_path, sizeof(tmp_path))) {
		return ESP_ERR_INVALID_SIZE;
	}

	FILE *f = fopen(tmp_path, "w");
	if (!f) {
		ESP_LOGW(TAG, "Cannot create %s (errno %d)", tmp_path, errno);
		return ESP_FAIL;
	}
	bool ok = fprintf(f, "%s\n", name) > 0;
	/* fclose() is where FatFS actually commits the file, so its result counts
	 * as much as the write's. */
	ok = (fclose(f) == 0) && ok;
	if (!ok) {
		ESP_LOGW(TAG, "Write to %s failed (errno %d)", tmp_path, errno);
		unlink(tmp_path);
		return ESP_FAIL;
	}

	/* ENOENT is the normal first-boot case, not an error. */
	if (unlink(path) != 0 && errno != ENOENT) {
		ESP_LOGW(TAG, "Cannot remove old %s (errno %d)", path, errno);
		unlink(tmp_path);
		return ESP_FAIL;
	}
	if (rename(tmp_path, path) != 0) {
		ESP_LOGW(TAG, "Cannot rename %s -> %s (errno %d)", tmp_path, path, errno);
		unlink(tmp_path);
		return ESP_FAIL;
	}

	ESP_LOGI(TAG, "Persisted boot skin '%s'", name);
	return ESP_OK;
}

esp_err_t skin_catalog_select_boot(const char *root, const char *preferred_default,
								   char out[SKIN_CATALOG_NAME_MAX + 1]) {
	if (!root || !out) {
		return ESP_ERR_INVALID_ARG;
	}
	out[0] = '\0';

	char name[SKIN_CATALOG_NAME_MAX + 1];
	if (skin_catalog_read_active(root, name) == ESP_OK) {
		if (skin_catalog_exists(root, name)) {
			ESP_LOGI(TAG, "Boot skin '%s' (persisted)", name);
			memcpy(out, name, sizeof(name));
			return ESP_OK;
		}
		ESP_LOGW(TAG, "Persisted skin '%s' not found under %s", name, root);
	}

	if (preferred_default && skin_catalog_exists(root, preferred_default)) {
		ESP_LOGI(TAG, "Boot skin '%s' (default)", preferred_default);
		strncpy(out, preferred_default, SKIN_CATALOG_NAME_MAX);
		out[SKIN_CATALOG_NAME_MAX] = '\0';
		return ESP_OK;
	}

	/* readdir() order is filesystem-defined, so keep the smallest valid name
	 * rather than the first one seen: same SD card, same boot skin. The name
	 * check also skips ".", "..", and .active itself. */
	DIR *dir = opendir(root);
	if (!dir) {
		ESP_LOGW(TAG, "Cannot open skins root %s", root);
		return ESP_ERR_NOT_FOUND;
	}
	struct dirent *entry;
	while ((entry = readdir(dir)) != NULL) {
		if (!skin_catalog_name_valid(entry->d_name) || !skin_catalog_exists(root, entry->d_name)) {
			continue;
		}
		if (out[0] == '\0' || strcmp(entry->d_name, out) < 0) {
			memcpy(out, entry->d_name, strlen(entry->d_name) + 1);
		}
	}
	closedir(dir);

	if (out[0] == '\0') {
		ESP_LOGW(TAG, "No skin with a skin.json under %s", root);
		return ESP_ERR_NOT_FOUND;
	}
	ESP_LOGI(TAG, "Boot skin '%s' (first found)", out);
	return ESP_OK;
}
