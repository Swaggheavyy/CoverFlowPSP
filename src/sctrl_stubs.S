	.set noreorder

#include "pspimport.s"

/* Custom firmware SystemCtrl (ARK-4 / PRO / LME), user-mode exports.
 * NIDs from ARK-4 libs/SystemCtrlForUser; SetUmdFile and SetBootConfFileIndex use
 * the PRO NIDs that ARK-4 also exports, so the same EBOOT works on both. */
	IMPORT_START "SystemCtrlForUser",0x40090000
	IMPORT_FUNC  "SystemCtrlForUser",0x2D10FB28,sctrlKernelLoadExecVSHWithApitype
	IMPORT_FUNC  "SystemCtrlForUser",0x1090A2E1,sctrlHENGetVersion
	IMPORT_FUNC  "SystemCtrlForUser",0xB64186D0,sctrlSESetUmdFile
	IMPORT_FUNC  "SystemCtrlForUser",0x5CB025F0,sctrlSESetBootConfFileIndex
	IMPORT_FUNC  "SystemCtrlForUser",0x31C6160D,sctrlSESetDiscType
