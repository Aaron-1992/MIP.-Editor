#ifndef RESOURCE_H
#define RESOURCE_H

// Menu
#define IDR_MAINMENU   101

#define ID_FILE_NEW      4001
#define ID_FILE_OPEN     4002
#define ID_FILE_SAVE     4003
#define ID_FILE_SAVEAS   4004
#define ID_FILE_TILESET  4005
#define ID_FILE_EXPORT   4006
#define ID_FILE_EXIT     4007

#define ID_EDIT_UNDO      4101
#define ID_EDIT_SELECTALL 4102
#define ID_EDIT_CLEARSEL  4103
#define ID_EDIT_COPYPART  4104
#define ID_EDIT_SAVEPART  4105
#define ID_EDIT_LOADPART  4106
#define ID_EDIT_PASTE     4107

#define ID_LAYER_BG   4201
#define ID_LAYER_MAIN 4202
#define ID_LAYER_FG   4203
#define ID_VIEW_GRID  4204

#define ID_VIEW_FULL   4301
#define ID_VIEW_ZIN    4302
#define ID_VIEW_ZOUT   4303
#define ID_VIEW_ZRESET 4304
#define ID_VIEW_FIT    4305
#define ID_VIEW_TILES  4306

#define ID_HELP_ABOUT 4401

// Dialogs
#define IDD_NEW   201
#define IDC_COLS  1001
#define IDC_ROWS  1002
#define IDC_PRESET_SMALL   1005
#define IDC_PRESET_MEDIUM  1006
#define IDC_PRESET_LARGE   1007
#define IDC_PRESET_LABEL   1008

// Control ids
#define IDC_TOOL_BASE 5000   // +1..+6
#define IDC_LAYER_BASE 5100  // +1..+3
#define IDC_VIS_BASE  5200  // +1..+3
#define IDC_LABEL_LAYER 5300
#define IDC_LABEL_VIS   5301
#define IDC_STATUS      5302
#define IDC_BRAND       5303

#endif
