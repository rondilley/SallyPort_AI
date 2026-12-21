/* batch.h - `sallyport batch` (FR-05, TC-05 levels a and b, TC-08).
 *
 * The batch command writes a list of the image files of a folder, then
 * starts one item process (`sallyport batch-item`) for each image, with
 * some in parallel. An item process writes one status row. The image paths
 * go only into the list file, never into a command line (invariant 6).
 */
#ifndef SP_BATCH_H
#define SP_BATCH_H

#include <stddef.h>

/* Status row fields, tab-separated, in this order. No image bytes (DR-06). */
#define SP_BATCH_ROW_HEADER                                                                                  \
    "index\tfile\tsha256\tclass\tmachine\tlevel\tport\ttc04\tfailure_class\tdetail\ttool_version\t"          \
    "tc13_instructions\ttc13_ram_instructions\ttc13_executions\ttc13_ram_executions\ttc13_ram_not_in_image\t"  \
    "tc13_ram_written_after_execution\ttc13_variant_addresses"

/* The count of fields in a status row. The 7 TC-13 fields come from the
 * JSON report of the port (tool/batch_tc13.h); "-" if there is no port. */
#define SP_BATCH_ROW_FIELDS 18
#define SP_BATCH_TC13_NONE "-\t-\t-\t-\t-\t-\t-"

/* The failure classes of TC-08. */
#define SP_FAIL_NONE "-"
#define SP_FAIL_BAD_IMAGE "bad image"
#define SP_FAIL_NEEDS_OS "needs Atari OS"
#define SP_FAIL_UNSUPPORTED "unsupported format"
#define SP_FAIL_MISSED "missed-code stop"
#define SP_FAIL_ORACLE "oracle error"
#define SP_FAIL_DEFECT "SallyPort defect"
#define SP_FAIL_UNCLASSIFIED "not classified"
#define SP_FAIL_OUT_OF_SCOPE "class not in scope"

/* `sallyport batch FOLDER --out DIR [...]`. self: the path of this tool. */
int sp_batch_main(int argc, char **argv, const char *self, int cores);

/* The image path of list entry index (0 = first image) of the list file
 * of a batch. Returns 0, or -1 if there is no such entry. */
int sp_batch_list_get(const char *list_path, unsigned long index, char *path, size_t cap, char *rel,
                      size_t rel_cap);

/* Removes the files in a folder and the folder (one level). */
void sp_batch_rm_dir(const char *dir);

/* Replaces tabs and line ends with spaces (a field of a status row). */
void sp_batch_field(char *s);

/* The absolute path of this executable. Returns 0 or -1. */
int sp_batch_self_path(const char *argv0, char *out, size_t cap);

/* 1 if the text can go between double quotes on a command line of the
 * host shell (sh or cmd) with no change of meaning. */
int sp_batch_cmd_safe(const char *s);

#endif
