/*
 * sp_path.h - folder helpers of the port tool.
 */
#ifndef SP_PATH_H
#define SP_PATH_H

/* Makes each folder of the parent path of the file path, as `mkdir -p`
 * does. '/' separates the names, and on Windows '\' also does. A name that
 * is there already is not an error. Returns 0, or -1 if the parent folder
 * is not there after the calls (path too long, no permission, or a file
 * with the name of a folder). */
int sp_make_parents(const char *path);

#endif
