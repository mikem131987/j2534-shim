#include <windows.h>
#include <iostream>
#include "../include/j2534_stub.h"

// Function pointer types
typedef J2534_Status (WINAPI *Fn_PassThruOpen)(LPVOID, ULONG*);
typedef J2534_Status (WINAPI *Fn_PassThruClose)(ULONG);
typedef J2534_Status (WINAPI *Fn_PassThruReadVersion)(CHAR*, CHAR*, CHAR*, CHAR*);

int main() {
    // Load the DLL
    HMODULE hDll = LoadLibraryA("../build/libj2534_shim.dll");
    if (!hDll) {
        std::cout << "Failed to load DLL. Error: " << GetLastError() << std::endl;
        return 1;
    }

    // Get function pointers
    auto fpOpen = (Fn_PassThruOpen)GetProcAddress(hDll, "PassThruOpen");
    auto fpClose = (Fn_PassThruClose)GetProcAddress(hDll, "PassThruClose");
    auto fpReadVersion = (Fn_PassThruReadVersion)GetProcAddress(hDll, "PassThruReadVersion");

    if (!fpOpen || !fpClose || !fpReadVersion) {
        std::cout << "Failed to get function pointers" << std::endl;
        FreeLibrary(hDll);
        return 1;
    }

    // Test PassThruReadVersion
    char driverVer[80] = {0};
    char dllVer[80] = {0};
    char apiVer[80] = {0};
    char firmwareVer[80] = {0};

    J2534_Status status = fpReadVersion(driverVer, dllVer, apiVer, firmwareVer);
    std::cout << "PassThruReadVersion returned: " << status << std::endl;
    if (status == 0) {
        std::cout << "Driver Version: " << driverVer << std::endl;
        std::cout << "DLL Version: " << dllVer << std::endl;
        std::cout << "API Version: " << apiVer << std::endl;
        std::cout << "Firmware Version: " << firmwareVer << std::endl;
    }

    // Test PassThruOpen
    ULONG deviceId = 0;
    status = fpOpen(nullptr, &deviceId);
    std::cout << "PassThruOpen returned: " << status << std::endl;
    if (status == 0) {
        std::cout << "Device ID: " << deviceId << std::endl;

        // Test PassThruClose
        status = fpClose(deviceId);
        std::cout << "PassThruClose returned: " << status << std::endl;
    }

    FreeLibrary(hDll);
    return 0;
}