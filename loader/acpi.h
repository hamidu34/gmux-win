/* The table that Windows needs while the panel runs on Intel: see acpi.c. */
#ifndef ACPI_H
#define ACPI_H

#include "loader.h"

typedef enum ACPI_RESULT {
    ACPI_NOT_TRIED = 0,
    ACPI_ADDED,
    ACPI_NO_TABLES,     /* the firmware offers no ACPI 2.0 tables */
    ACPI_BROKEN,        /* a table that we need is missing or has a wrong checksum */
    ACPI_NO_WAKE,       /* the firmware's _WAK is not there exactly once */
    ACPI_NO_MEMORY,
    ACPI_READ_ONLY      /* the tables do not keep what is written */
} ACPI_RESULT;

/* Changes everything or nothing. Any result but ACPI_ADDED means nothing. */
ACPI_RESULT AddPanelTable(EFI_SYSTEM_TABLE *System);

/* Undoes AddPanelTable, for when Windows did not start. */
void TakeBackPanelTable(EFI_BOOT_SERVICES *Boot);

#endif
