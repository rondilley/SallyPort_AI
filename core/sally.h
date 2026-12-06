/*
 * sally.h - public interface of libsally, the SallyPort hardware library.
 *
 * libsally links into each SallyPort output and into the port tool. It must
 * not contain the 6502 interpreter (REQUIREMENTS AR-07); the interpreter is
 * the separate library libsally_interp.
 */
#ifndef SALLY_H
#define SALLY_H

#ifdef __cplusplus
extern "C" {
#endif

/* Version of the hardware library, "MAJOR.MINOR.PATCH" (from CMake). */
const char *sally_version(void);

#ifdef __cplusplus
}
#endif

#endif /* SALLY_H */
