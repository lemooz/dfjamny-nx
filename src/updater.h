#ifndef DEFJAM_UPDATER_H
#define DEFJAM_UPDATER_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Start non-blocking background GitHub release check on boot. */
void defjam_updater_start_async(void);

/* Trigger a manual GitHub release check from the Mod Menu. */
void defjam_updater_check_manual(void);

/* Copy current status banner text into buf; returns 1 if active, 0 if empty/expired. */
int  defjam_updater_get_banner(char *buf, size_t cap);

/* Non-zero if a newer NRO was downloaded and atomically staged. */
int  defjam_updater_is_ready(void);

/* Copy installed release tag (e.g. "v1.0.2") into buf. */
void defjam_updater_get_installed_tag(char *buf, size_t cap);

#ifdef __cplusplus
}
#endif

#endif
