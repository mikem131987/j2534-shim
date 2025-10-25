// Minimal J2534 types and function typedefs used by the shim.
// This file intentionally contains a compact subset of J2534 types to avoid
// bringing in full external headers. This shim forwards calls to a real
// provider DLL; the real provider provides full compliance.

#pragma once

#include <windows.h>

// Basic integer aliases used by J2534 API
typedef unsigned long   ULONG;
typedef unsigned long   DWORD;
typedef unsigned long*  PULONG;
typedef void*           LPVOID;

// J2534 status codes are long (typedef'd here for clarity)
typedef long            J2534_Status;

// Function pointer typedefs (stdcall) for J2534 functions we forward
typedef J2534_Status (WINAPI *Fn_PassThruOpen)(LPVOID pName, ULONG *pDeviceID);
typedef J2534_Status (WINAPI *Fn_PassThruClose)(ULONG DeviceID);
typedef J2534_Status (WINAPI *Fn_PassThruConnect)(ULONG DeviceID, ULONG ProtocolID, ULONG Flags, ULONG *pChannelID);
typedef J2534_Status (WINAPI *Fn_PassThruDisconnect)(ULONG ChannelID);
typedef J2534_Status (WINAPI *Fn_PassThruReadMsgs)(ULONG ChannelID, LPVOID pMsg, ULONG *pNumMsgs, ULONG Timeout);
typedef J2534_Status (WINAPI *Fn_PassThruWriteMsgs)(ULONG ChannelID, LPVOID pMsg, ULONG *pNumMsgs, ULONG Timeout);
typedef J2534_Status (WINAPI *Fn_PassThruIoctl)(ULONG ChannelID, ULONG IoctlID, LPVOID pInput, ULONG InputSize, LPVOID pOutput, ULONG OutputSize, ULONG *pBytesReturned);
typedef J2534_Status (WINAPI *Fn_PassThruStartMsgFilter)(ULONG ChannelID, ULONG FilterType, LPVOID pMask, LPVOID pPattern, LPVOID pFlowControl, ULONG *pFilterID);
typedef J2534_Status (WINAPI *Fn_PassThruStopMsgFilter)(ULONG FilterID);
typedef J2534_Status (WINAPI *Fn_PassThruStartPeriodicMsg)(ULONG ChannelID, LPVOID pMsg, ULONG TimeInterval, ULONG *pMsgID);
typedef J2534_Status (WINAPI *Fn_PassThruStopPeriodicMsg)(ULONG MsgID);
typedef J2534_Status (WINAPI *Fn_PassThruSetProgrammingVoltage)(ULONG DeviceID, ULONG PinNumber, ULONG Voltage);
typedef J2534_Status (WINAPI *Fn_PassThruReadVersion)(CHAR *pDriverVersion, CHAR *pDllVersion, CHAR *pFirmwareVersion, CHAR *pApiVersion);
typedef J2534_Status (WINAPI *Fn_PassThruGetLastError)(CHAR *pErrorDescription, ULONG *pErrorDescriptionSize);

// Standard J2534 PASSTHRU_MSG (simplified). Data array length per spec is large
// (typically 4128). We use 4128 to be compatible with most implementations.
typedef struct {
	ULONG ProtocolID;
	ULONG RxStatus;
	ULONG TxFlags;
	ULONG Timestamp;
	ULONG DataSize;
	unsigned char Data[4128];
} PASSTHRU_MSG;
