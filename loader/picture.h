/* The boot picture in the Intel GPU's memory: see picture.c. */
#ifndef PICTURE_H
#define PICTURE_H

#include "intel.h"

/* Makes room for the picture and tries it out. Returns 0 if that does not work.
 * Needs SetFourLanes first, which checks that this is the right Mac. */
int PreparePicture(EFI_BOOT_SERVICES *Boot);

/* From here on, whoever asks the firmware for the screen gets that picture. */
void OfferPicture(void);

/* Undoes OfferPicture. Must run before the loader ends: its code answers those questions. */
void TakeBackPicture(void);

#endif
