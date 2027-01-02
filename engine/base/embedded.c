#include "ccurate/embedded.h"
#include "ccurate/transfer.h"
#include <string.h>

/* Attribute records, followed when flagged by a bounded field list,
 * one coverage code and a little-endian length including this footer.
 * Size checks are independent of any particular catalog or archive. */
size_t cc_attribute_size(const struct cc_entry *e)
{
    size_t n = e->metadata_size;
    if (!(e->meta_flags & CC_META_EMBEDDED))
        return n;
    if (!e->metadata || n < 5)
        return 0;
    const uint8_t *p = e->metadata + n - 4;
    uint32_t length = p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    return length < 5 || length > n || length > CC_TAG_BYTES ? 0 : n - length;
}

bool cc_next_field(const struct cc_entry *e, size_t *at, struct cc_field *field)
{
    if (!(e->meta_flags & CC_META_EMBEDDED) || e->metadata_size < 5 || !e->metadata)
        return false;
    size_t end = e->metadata_size - 5;
    if (*at > end || end - *at < 4)
        return false;
    const uint8_t *p = e->metadata + *at;
    size_t name = p[0], size = p[2] | ((size_t)p[3] << 8);
    if (!name || name > 64 || size + name + 4 > end - *at || p[1] < CC_TEXT ||
        p[1] > CC_UNAVAILABLE || memchr(p + 4, 0, name))
        return false;
    *field = (struct cc_field){.name = p + 4, .name_size = name, .type = p[1],
                              .data = p + 4 + name, .size = size};
    *at += size + name + 4;
    return true;
}

bool cc_embedded_valid(const struct cc_entry *e)
{
    if ((e->meta_flags & CC_META_NO_XATTR) &&
        (cc_attribute_size(e) || e->meta_flags & CC_META_PARTIAL)) {
        return false;
    }
    if (!(e->meta_flags & CC_META_EMBEDDED))
        return !(e->meta_flags & CC_META_HEADER_PARTIAL) || e->kind == CC_FILE;
    if (e->kind != CC_FILE || !e->metadata || e->metadata_size < 5)
        return false;
    size_t at = cc_attribute_size(e);
    const uint8_t *footer = e->metadata + e->metadata_size - 5;
    size_t length = footer[1] | ((size_t)footer[2] << 8);
    if (length != e->metadata_size - at || length > CC_TAG_BYTES || footer[3] || footer[4] ||
        *footer > CC_HEADER_UNSUPPORTED || !!*footer != !!(e->meta_flags & CC_META_HEADER_PARTIAL))
        return false;
    struct cc_field field;
    size_t count = 0;
    while (at < e->metadata_size - 5) {
        if (++count > CC_TAG_COUNT || !cc_next_field(e, &at, &field))
            return false;
    }
    return true;
}

const char *cc_header_problem(const struct cc_entry *e)
{
    if (!(e->meta_flags & CC_META_HEADER_PARTIAL))
        return "";
    if (!(e->meta_flags & CC_META_EMBEDDED) || !e->metadata || e->metadata_size < 5)
        return "Insufficient space to record embedded fields.";
    switch (e->metadata[e->metadata_size - 5]) {
    case CC_HEADER_INVALID: return "Malformed or truncated embedded fields.";
    case CC_HEADER_LIMIT:
        return "Embedded metadata limit reached (1 MiB sample, 256 fields, 64-byte names, "
               "65,535 bytes total). Some fields are unavailable.";
    case CC_HEADER_COMPRESSED: return "Compressed embedded fields could not be decoded.";
    case CC_HEADER_MEMORY: return "Insufficient memory to inspect embedded fields.";
    case CC_HEADER_READ: return "The embedded header could not be read.";
    case CC_HEADER_UNSUPPORTED: return "Embedded field format is unsupported.";
    default: return "Incomplete embedded metadata.";
    }
}

static uint32_t le32(const uint8_t *p)
{
    return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

bool cc_next_attribute(const struct cc_entry *e, size_t *at, struct cc_field *field)
{
    size_t end = cc_attribute_size(e);
    if (!e->metadata || *at > end || end - *at < 8) {
        return false;
    }
    const uint8_t *p = e->metadata + *at;
    size_t name = le32(p), size = le32(p + 4), left = end - *at - 8;
    if (name > left || size > left - name || memchr(p + 8, 0, name) ||
        (!name && e->kind != CC_LINK)) {
        return false;
    }
    *field = (struct cc_field){.name = p + 8, .name_size = name, .data = p + 8 + name,
                               .size = size, .type = name ? CC_BINARY : CC_TEXT};
    *at += 8 + name + size;
    return true;
}

bool cc_metadata_valid(const struct cc_entry *e)
{
    if (!e || !cc_embedded_valid(e)) {
        return false;
    }
    size_t n = cc_attribute_size(e), at = 0;
    struct cc_field field;
    while (at < n) {
        if (!cc_next_attribute(e, &at, &field) || !field.name_size) {
            return false;
        }
    }
    return true;
}

/* Stable categories can be opened on an OS whose errno values differ.
 * The observation describes the last publication, not a live check. */
const char *cc_read_problem(const struct cc_entry *e)
{
    switch (e->read_issue) {
    case CC_READ_DENIED: return "Access denied. Check read permission.";
    case CC_READ_MISSING: return "Missing at open. Refresh the containing folder.";
    case CC_READ_OPEN: return "Open failed. Check the source and retry.";
    case CC_READ_BUSY: return "Locked by another process. Close the writer and retry.";
    case CC_READ_LOCK: return "Shared lock failed. Check file system locking.";
    case CC_READ_CHANGED: return "Changed during reading. Wait for writes to finish.";
    case CC_READ_DATA: return "Read or hashing failed. Check the source and retry.";
    case CC_READ_LENGTH: return "Read length differs from the observed size.";
    case CC_READ_STAT: return "Could not recheck file attributes. Check the mount.";
    default: return e->kind == CC_DIR ? "Folder" : e->verified ? "Verified" : "Unverified";
    }
}

const char *cc_attribute_problem(const struct cc_entry *e)
{
    if (e->meta_flags & CC_META_NO_XATTR) {
        return "Extended attributes are unsupported on this source.";
    }
    switch (e->attribute_issue) {
    case CC_ATTR_UNOBSERVED: return "Extended attributes could not be inspected.";
    case CC_ATTR_DENIED: return "Permission denied reading extended attributes.";
    case CC_ATTR_LIST: return "Could not list extended attributes.";
    case CC_ATTR_VALUE: return "Could not read an extended attribute.";
    case CC_ATTR_LIMIT: return "An extended attribute exceeds the catalog frame limit.";
    case CC_ATTR_MEMORY: return "Insufficient memory while reading extended attributes.";
    case CC_ATTR_CHANGED: return "Stable extended attributes could not be confirmed.";
    default: return e->meta_flags & CC_META_PARTIAL ? "Incomplete extended attributes." : "";
    }
}
