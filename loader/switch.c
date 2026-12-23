/*
 * Gives the panel and the boot picture to the Intel GPU for this boot. Linked only into
 * gpuselect-intel.efi.
 *
 * The screen goes dark here, and stays dark until the Intel driver in Windows lights
 * it. Nothing is stored: the firmware chooses the GPU afresh at the next start.
 */
#include "switch.h"
#include "picture.h"
#include "gmux_efi.h"
#include "../inc/gmux_switch.h"

SWITCH_RESULT SwitchPanelToIntel(EFI_SYSTEM_TABLE *System, PANEL_RESULT Panel)
{
    SWITCH_RESULT result;
    GMUX_STATE state;
    GMUX_IO io;
    UINTN level;

    if (!GmuxOpen(System, 1, &io, &level)) {
        return SWITCH_REFUSED;
    }
    result = GmuxReadState(&io, &state) == GMUX_OK ? SetFourLanes(System->BootServices, Panel) : SWITCH_NO_GMUX;
    if (result == SWITCH_LANES_ONLY) {
        if (!PreparePicture(System->BootServices)) {
            result = SWITCH_NO_PICTURE;
        } else if (GmuxMovePanel(&io, 1) != GMUX_OK) {
            GmuxMovePanel(&io, 0);
            result = SWITCH_TAKEN_BACK;
        } else {
            OfferPicture();
            result = SWITCH_DONE;
        }
    }
    GmuxClose(System, level);
    return result;
}
