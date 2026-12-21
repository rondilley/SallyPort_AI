/*
 * test_batch_tc13.c - the TC-13 parser of `sallyport batch`
 * (tool/batch_tc13.c): a report line in the format of tool/sallyport.c,
 * keys that are not there, a bad value, and the read of a file.
 * argv[1]: a folder for a temporary file.
 */
#include <stdio.h>
#include <string.h>

#include "batch_tc13.h"

static int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            printf("FAIL %s:%d: %s\n", __func__, __LINE__, #cond);             \
            failures++;                                                        \
        }                                                                      \
    } while (0)

/* The format of the "tc13" line of tool/sallyport.c (write_json). */
static const char good[] =
    "{\n  \"image\": \"x.xex\",\n"
    "  \"capture\": {\"instructions\": 1, \"ram_instructions\": 1},\n"
    "  \"tc13\": {\"instructions\": 4961, \"ram_instructions\": 4961, \"executions\": 912345678901, "
    "\"ram_executions\": 912345678901, \"ram_not_in_image\": 16, \"ram_written_after_execution\": 489, "
    "\"variant_addresses\": 10},\n"
    "  \"cosim\": {\"result\": \"pass\"}\n}\n";

static void test_parse(void)
{
    sp_batch_tc13 t;
    memset(&t, 0, sizeof t);
    CHECK(sp_batch_tc13_parse(good, &t) == 0);
    CHECK(t.instructions == 4961u);
    CHECK(t.ram_instructions == 4961u);
    CHECK(t.executions == 912345678901ull);
    CHECK(t.ram_executions == 912345678901ull);
    CHECK(t.not_in_image == 16u);
    CHECK(t.written == 489u);
    CHECK(t.variants == 10u);
}

static void test_bad(void)
{
    sp_batch_tc13 t;
    /* No tc13 object. */
    CHECK(sp_batch_tc13_parse("{\"capture\": {\"instructions\": 1}}", &t) != 0);
    /* A key is not there. */
    CHECK(sp_batch_tc13_parse("\"tc13\": {\"instructions\": 5, \"ram_instructions\": 1, \"executions\": 9, "
                              "\"ram_executions\": 2, \"ram_not_in_image\": 0, \"variant_addresses\": 0}",
                              &t) != 0);
    /* A key of a different object after the closing brace does not count. */
    CHECK(sp_batch_tc13_parse("\"tc13\": {\"instructions\": 5, \"ram_instructions\": 1, \"executions\": 9, "
                              "\"ram_executions\": 2, \"ram_not_in_image\": 0, \"variant_addresses\": 0}, "
                              "\"x\": {\"ram_written_after_execution\": 3}",
                              &t) != 0);
    /* A value that is not a number. */
    CHECK(sp_batch_tc13_parse("\"tc13\": {\"instructions\": -5, \"ram_instructions\": 1, \"executions\": 9, "
                              "\"ram_executions\": 2, \"ram_not_in_image\": 0, \"ram_written_after_execution\": 0, "
                              "\"variant_addresses\": 0}",
                              &t) != 0);
    /* More RAM instructions than instructions. */
    CHECK(sp_batch_tc13_parse("\"tc13\": {\"instructions\": 1, \"ram_instructions\": 2, \"executions\": 9, "
                              "\"ram_executions\": 2, \"ram_not_in_image\": 0, \"ram_written_after_execution\": 0, "
                              "\"variant_addresses\": 0}",
                              &t) != 0);
}

static void test_read(const char *dir)
{
    char path[1024];
    sp_batch_tc13 t;
    FILE *f;
    snprintf(path, sizeof path, "%s/test_batch_tc13.json", dir);
    f = fopen(path, "wb");
    CHECK(f != NULL);
    if (f == NULL)
        return;
    fputs(good, f);
    fclose(f);
    memset(&t, 0, sizeof t);
    CHECK(sp_batch_tc13_read(path, &t) == 0);
    CHECK(t.written == 489u && t.variants == 10u);
    remove(path);
    CHECK(sp_batch_tc13_read(path, &t) != 0);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        printf("usage: test_batch_tc13 FOLDER\n");
        return 2;
    }
    test_parse();
    test_bad();
    test_read(argv[1]);
    if (failures) {
        printf("%d failures\n", failures);
        return 1;
    }
    printf("batch_tc13: all checks pass\n");
    return 0;
}
