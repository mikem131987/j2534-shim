#include <windows.h>
#include "../include/j2534_stub.h"

extern "C" __declspec(dllexport) J2534_Status WINAPI PassThruOpen(LPVOID pName, ULONG *pDeviceID) {
    if (pDeviceID) *pDeviceID = 1;
    return 0;
}

extern "C" __declspec(dllexport) J2534_Status WINAPI PassThruClose(ULONG DeviceID) {
    return 0;
}

extern "C" __declspec(dllexport) J2534_Status WINAPI PassThruConnect(ULONG DeviceID, ULONG ProtocolID, ULONG Flags, ULONG *pChannelID) {
    if (pChannelID) *pChannelID = 1;
    return 0;
}

extern "C" __declspec(dllexport) J2534_Status WINAPI PassThruDisconnect(ULONG ChannelID) {
    return 0;
}

extern "C" __declspec(dllexport) J2534_Status WINAPI PassThruReadMsgs(ULONG ChannelID, LPVOID pMsg, ULONG *pNumMsgs, ULONG Timeout) {
    if (pNumMsgs) *pNumMsgs = 0;
    return 0;
}

extern "C" __declspec(dllexport) J2534_Status WINAPI PassThruWriteMsgs(ULONG ChannelID, LPVOID pMsg, ULONG *pNumMsgs, ULONG Timeout) {
    if (pNumMsgs) *pNumMsgs = 1;
    return 0;
}

extern "C" __declspec(dllexport) J2534_Status WINAPI PassThruStartMsgFilter(ULONG ChannelID, ULONG FilterType, LPVOID pMask, LPVOID pPattern, LPVOID pFlowControl, ULONG *pFilterID) {
    if (pFilterID) *pFilterID = 1;
    return 0;
}

extern "C" __declspec(dllexport) J2534_Status WINAPI PassThruStopMsgFilter(ULONG FilterID) {
    return 0;
}

extern "C" __declspec(dllexport) J2534_Status WINAPI PassThruSetProgrammingVoltage(ULONG DeviceID, ULONG PinNumber, ULONG Voltage) {
    return 0;
}

extern "C" __declspec(dllexport) J2534_Status WINAPI PassThruReadVersion(CHAR *pDriverVersion, CHAR *pDllVersion, CHAR *pApiVersion, CHAR *pFirmwareVersion) {
    if (pDriverVersion) strcpy(pDriverVersion, "Test Driver 1.0");
    if (pDllVersion) strcpy(pDllVersion, "Test DLL 1.0");
    if (pApiVersion) strcpy(pApiVersion, "04.04");
    if (pFirmwareVersion) strcpy(pFirmwareVersion, "TEST-01");
    return 0;
}

extern "C" __declspec(dllexport) J2534_Status WINAPI PassThruIoctl(ULONG ChannelID, ULONG IoctlID, LPVOID pInput, ULONG InputSize, LPVOID pOutput, ULONG OutputSize, ULONG *pBytesReturned) {
    if (pBytesReturned) *pBytesReturned = 0;
    return 0;
}

extern "C" __declspec(dllexport) J2534_Status WINAPI PassThruGetLastError(CHAR *pErrorDescription, ULONG *pErrorDescriptionSize) {
    if (pErrorDescription && pErrorDescriptionSize && *pErrorDescriptionSize > 0) {
        strcpy(pErrorDescription, "No error");
        *pErrorDescriptionSize = 8;
    }
    return 0;
}

extern "C" __declspec(dllexport) J2534_Status WINAPI PassThruStartPeriodicMsg(ULONG ChannelID, LPVOID pMsg, ULONG TimeInterval, ULONG *pMsgID) {
    if (pMsgID) *pMsgID = 1;
    return 0;
}

extern "C" __declspec(dllexport) J2534_Status WINAPI PassThruStopPeriodicMsg(ULONG MsgID) {
    return 0;
}