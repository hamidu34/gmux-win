#ifndef SWITCH_H
#define SWITCH_H

#include "intel.h"

typedef enum SWITCH_RESULT {
    SWITCH_NOT_TRIED = 0,
    SWITCH_DONE,
    SWITCH_REFUSED,     /* not this Mac, no panel description, or port A not ready */
    SWITCH_NO_LANES,    /* port A did not accept 4 lanes; gmux not touched */
    SWITCH_NO_GMUX,     /* gmux absent or stuck; nothing changed */
    SWITCH_TAKEN_BACK,  /* the gmux did not switch; told it to go back to AMD */
    SWITCH_LANES_ONLY,  /* 4 lanes set; gmux not touched */
    SWITCH_NO_PICTURE   /* no room for the boot picture in Intel's memory; gmux not touched */
} SWITCH_RESULT;

SWITCH_RESULT SetFourLanes(EFI_BOOT_SERVICES *Boot, PANEL_RESULT Panel);
SWITCH_RESULT SwitchPanelToIntel(EFI_SYSTEM_TABLE *System, PANEL_RESULT Panel);

#endif
