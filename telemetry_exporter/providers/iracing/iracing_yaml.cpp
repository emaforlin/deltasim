#include "iracing_yaml.h"

#include <cstdlib>
#include <cstring>

namespace {

struct Line {
    const char* begin;
    const char* end;  // one past the last character, newline excluded
};

/* A parsed `  - key: value` / `  key: value` line. */
struct Entry {
    int indent;      // columns before the '-' (item) or before the key
    bool is_item;    // line opens a block-sequence item
    bool has_key;    // a `key:` was found at all
    const char* key;
    size_t key_len;
    const char* value;
    size_t value_len;
};

bool NextLine(const char*& p, const char* end, Line& line) {
    if (p >= end) {
        return false;
    }
    line.begin = p;
    const char* nl = static_cast<const char*>(memchr(p, '\n', static_cast<size_t>(end - p)));
    if (nl) {
        line.end = nl;
        p = nl + 1;
    } else {
        line.end = end;
        p = end;
    }
    // Tolerate CRLF.
    if (line.end > line.begin && line.end[-1] == '\r') {
        --line.end;
    }
    return true;
}

Entry ParseEntry(const Line& line) {
    Entry e = {};
    const char* p = line.begin;

    while (p < line.end && *p == ' ') {
        ++p;
    }
    e.indent = static_cast<int>(p - line.begin);

    if (p < line.end && *p == '-' && (p + 1 == line.end || p[1] == ' ')) {
        e.is_item = true;
        ++p;
        while (p < line.end && *p == ' ') {
            ++p;
        }
    }

    const char* key_begin = p;
    const char* colon = nullptr;
    for (const char* q = p; q < line.end; ++q) {
        if (*q == ':') {
            colon = q;
            break;
        }
        // Comments and stray text mean this is not a key line we care about.
        if (*q == '#') {
            break;
        }
    }
    if (!colon || colon == key_begin) {
        return e;
    }

    e.has_key = true;
    e.key = key_begin;
    e.key_len = static_cast<size_t>(colon - key_begin);

    const char* v = colon + 1;
    while (v < line.end && (*v == ' ' || *v == '\t')) {
        ++v;
    }
    const char* v_end = line.end;
    while (v_end > v && (v_end[-1] == ' ' || v_end[-1] == '\t')) {
        --v_end;
    }
    // Strip a matching pair of surrounding quotes.
    if (v_end - v >= 2 && (*v == '\'' || *v == '"') && v_end[-1] == *v) {
        ++v;
        --v_end;
    }
    e.value = v;
    e.value_len = static_cast<size_t>(v_end - v);
    return e;
}

bool KeyEquals(const Entry& e, const char* key) {
    size_t key_len = strlen(key);
    return e.has_key && e.key_len == key_len && memcmp(e.key, key, key_len) == 0;
}

void CopyValue(const Entry& e, char* out, size_t out_size) {
    if (out_size == 0) {
        return;
    }
    size_t n = (e.value_len < out_size - 1) ? e.value_len : out_size - 1;
    memcpy(out, e.value, n);
    out[n] = '\0';
}

/* Locates the block sequence introduced by `list_key` and returns the span
 * covering all of its items. */
bool FindListSpan(const char* yaml, size_t len, const char* list_key, const char*& span_begin, const char*& span_end) {
    const char* p = yaml;
    const char* end = yaml + len;
    Line line;

    // 1. The `list_key:` line, whose value must be empty (the items follow).
    bool found = false;
    while (NextLine(p, end, line)) {
        Entry e = ParseEntry(line);
        if (KeyEquals(e, list_key) && e.value_len == 0) {
            found = true;
            break;
        }
    }
    if (!found) {
        return false;
    }

    // 2. The first item line establishes the indentation of the whole sequence.
    //    iRacing aligns `- ` with its parent key, but accept deeper indents too.
    span_begin = nullptr;
    int item_indent = -1;
    const char* line_start = p;
    while (NextLine(p, end, line)) {
        Entry e = ParseEntry(line);
        if (line.begin == line.end) {
            line_start = p;
            continue;  // blank line
        }
        if (e.is_item) {
            span_begin = line_start;
            item_indent = e.indent;
            break;
        }
        return false;  // the key had no sequence under it
    }
    if (!span_begin) {
        return false;
    }

    // 3. The sequence ends at the first non-blank line that neither opens an item
    //    nor belongs to one (i.e. a sibling or an outdented key).
    span_end = end;
    line_start = p;
    while (NextLine(p, end, line)) {
        Entry e = ParseEntry(line);
        if (line.begin == line.end) {
            line_start = p;
            continue;
        }
        if (!e.is_item && e.indent <= item_indent) {
            span_end = line_start;
            break;
        }
        line_start = p;
    }
    return true;
}

/* Iterates the items of a span located by FindListSpan, handing each item's own
 * span to `visit`. Stops early when `visit` returns false. */
template <typename Visitor>
void ForEachItem(const char* span_begin, const char* span_end, Visitor visit) {
    const char* p = span_begin;
    Line line;
    const char* item_begin = nullptr;
    const char* line_start = p;

    while (NextLine(p, span_end, line)) {
        Entry e = ParseEntry(line);
        if (e.is_item) {
            if (item_begin && !visit(item_begin, line_start)) {
                return;
            }
            item_begin = line_start;
        }
        line_start = p;
    }
    if (item_begin) {
        visit(item_begin, span_end);
    }
}

}  // namespace

bool YamlFindValue(const char* yaml, size_t len, const char* key, char* out, size_t out_size) {
    if (!yaml || len == 0 || !key || !out || out_size == 0) {
        return false;
    }

    const char* p = yaml;
    const char* end = yaml + len;
    Line line;
    while (NextLine(p, end, line)) {
        Entry e = ParseEntry(line);
        if (KeyEquals(e, key)) {
            CopyValue(e, out, out_size);
            return true;
        }
    }
    return false;
}

bool YamlFindInListItem(const char* yaml, size_t len, const char* list_key, const char* index_key, int index_value,
                        const char* key, char* out, size_t out_size) {
    if (!yaml || len == 0 || !out || out_size == 0) {
        return false;
    }

    const char* span_begin = nullptr;
    const char* span_end = nullptr;
    if (!FindListSpan(yaml, len, list_key, span_begin, span_end)) {
        return false;
    }

    bool found = false;
    ForEachItem(span_begin, span_end, [&](const char* item_begin, const char* item_end) {
        size_t item_len = static_cast<size_t>(item_end - item_begin);
        char idx[32];
        if (!YamlFindValue(item_begin, item_len, index_key, idx, sizeof(idx))) {
            return true;  // not the item we're after, keep looking
        }
        if (atoi(idx) != index_value) {
            return true;
        }
        found = YamlFindValue(item_begin, item_len, key, out, out_size);
        return false;  // matched the index; stop either way
    });

    return found;
}

int YamlCountListItems(const char* yaml, size_t len, const char* list_key) {
    return YamlCountListItemsExcluding(yaml, len, list_key, nullptr, nullptr);
}

int YamlCountListItemsExcluding(const char* yaml, size_t len, const char* list_key, const char* key,
                                const char* value) {
    if (!yaml || len == 0) {
        return 0;
    }

    const char* span_begin = nullptr;
    const char* span_end = nullptr;
    if (!FindListSpan(yaml, len, list_key, span_begin, span_end)) {
        return 0;
    }

    int count = 0;
    ForEachItem(span_begin, span_end, [&](const char* item_begin, const char* item_end) {
        if (key && value) {
            char found[64];
            size_t item_len = static_cast<size_t>(item_end - item_begin);
            if (YamlFindValue(item_begin, item_len, key, found, sizeof(found)) && strcmp(found, value) == 0) {
                return true;  // excluded
            }
        }
        ++count;
        return true;
    });

    return count;
}
