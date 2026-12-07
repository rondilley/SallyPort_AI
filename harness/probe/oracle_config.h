/*
 * oracle_config.h - fixed atari800 configuration for the harness probes
 * (SallyPort harness only). atari800 must not read a user file, so each run
 * gives the same frames.
 *
 * Build each probe with -DSP_ORACLE_CFG="\"<absolute path>/harness/probe/oracle.cfg\"".
 *
 * atari800 reads ~/.atari800.cfg when no -config option is given, and also
 * when the -config file does not exist (cfg.c, CFG_LoadConfig). Thus the probe
 * stops before libatari800_init if the file is not there.
 *
 * atari800 also searches some folders for Atari ROM files, and the AUTO OS
 * choice prefers a ROM file to AltirraOS (sysrom.c). SP_ORACLE_ARGS selects
 * AltirraOS and Altirra BASIC on the command line, which overrides any
 * configuration file.
 */
#ifndef SP_ORACLE_CONFIG_H
#define SP_ORACLE_CONFIG_H

#include <stdio.h>

#ifndef SP_ORACLE_CFG
#error "define SP_ORACLE_CFG as the path of harness/probe/oracle.cfg"
#endif

/* argv[0] must end with "atari800": libatari800 otherwise reads it as an image file. */
#define SP_ORACLE_ARGS "atari800", "-config", SP_ORACLE_CFG, \
    "-800-rev", "altirra", "-xl-rev", "altirra", "-basic-rev", "altirra"
#define SP_ORACLE_NARGS 9

/* Returns 0 if the configuration file can be read, 1 if not (with a message). */
static int sp_oracle_cfg_check(void)
{
    FILE *f = fopen(SP_ORACLE_CFG, "r");
    if (f == NULL) {
        fprintf(stderr, "oracle configuration file not found: %s\n", SP_ORACLE_CFG);
        return 1;
    }
    fclose(f);
    return 0;
}

#endif
