#include <windows.h>
#include <iostream>
#include <iomanip>
#include <fstream>
#include <thread>
#include <chrono>
#include "../include/j2534_stub.h"

// Helper to print hex data
std::string hexDump(const unsigned char* data, size_t len) {
    std::ostringstream ss;
    ss << std::hex << std::setfill('0');
    for (size_t i = 0; i < len; ++i) {
        ss << std::setw(2) << (int)data[i];
        if (i + 1 < len) ss << " ";
    }
    return ss.str();
}

// Create fake message rules file
void createFakeRulesFile() {
    std::ofstream f("fake_msgs.json");
    f << R"({
        "rules": [
            {
                "type": "on_write",
                "channel": 1,
                "match_hex": "1A 2B 3C",
                "responses": [
                    {
                        "delay_ms": 100,
                        "protocol": 6,
                        "data": "2B 3C 4D"
                    }
                ]
            },
            {
                "type": "periodic",
                "channel": 1,
                "interval_ms": 500,
                "responses": [
                    {
                        "protocol": 6,
                        "data": "FF EE DD"
                    }
                ]
            }
        ]
    })";
    f.close();
}

int main() {
    std::cout << "J2534 Comprehensive Test\n---------------------\n" << std::endl;

    // Create fake rules file
    createFakeRulesFile();

    // Set environment variables for the shim
    // Get current directory and set absolute paths
    wchar_t currentDir[MAX_PATH];
    GetCurrentDirectoryW(MAX_PATH, currentDir);
    
    std::wstring provider = std::wstring(currentDir) + L"\\fake_provider.dll";
    std::wstring fakemsgs = std::wstring(currentDir) + L"\\fake_msgs.json";
    std::wstring logfile = std::wstring(currentDir) + L"\\shim.log";
    
    SetEnvironmentVariableW(L"J2534_PROVIDER", provider.c_str());
    SetEnvironmentVariableW(L"J2534_SHIM_FAKE_IOCTL", L"0x8001:010203:0;0x9000:FFEE:1");
    SetEnvironmentVariableW(L"J2534_SHIM_FAKE_MSGS", fakemsgs.c_str());
    SetEnvironmentVariableW(L"J2534_SHIM_LOG", logfile.c_str());
    
    // Load the DLL
    HMODULE hDll = LoadLibraryA("../build/libj2534_shim.dll");
    if (!hDll) {
        std::cout << "Failed to load shim DLL. Error: " << GetLastError() << std::endl;
        return 1;
    }

    // Get all function pointers
    auto fpOpen = (J2534_Status (WINAPI *)(LPVOID, ULONG*))GetProcAddress(hDll, "PassThruOpen");
    auto fpClose = (J2534_Status (WINAPI *)(ULONG))GetProcAddress(hDll, "PassThruClose");
    auto fpConnect = (J2534_Status (WINAPI *)(ULONG, ULONG, ULONG, ULONG*))GetProcAddress(hDll, "PassThruConnect");
    auto fpDisconnect = (J2534_Status (WINAPI *)(ULONG))GetProcAddress(hDll, "PassThruDisconnect");
    auto fpReadMsgs = (J2534_Status (WINAPI *)(ULONG, LPVOID, ULONG*, ULONG))GetProcAddress(hDll, "PassThruReadMsgs");
    auto fpWriteMsgs = (J2534_Status (WINAPI *)(ULONG, LPVOID, ULONG*, ULONG))GetProcAddress(hDll, "PassThruWriteMsgs");
    auto fpStartMsgFilter = (J2534_Status (WINAPI *)(ULONG, ULONG, LPVOID, LPVOID, LPVOID, ULONG*))GetProcAddress(hDll, "PassThruStartMsgFilter");
    auto fpIoctl = (J2534_Status (WINAPI *)(ULONG, ULONG, LPVOID, ULONG, LPVOID, ULONG, ULONG*))GetProcAddress(hDll, "PassThruIoctl");

    if (!fpOpen || !fpClose || !fpConnect || !fpDisconnect || !fpReadMsgs || !fpWriteMsgs || !fpStartMsgFilter || !fpIoctl) {
        std::cout << "Failed to get function pointers" << std::endl;
        FreeLibrary(hDll);
        return 1;
    }

    // Test 1: Basic connection
    std::cout << "\nTest 1: Basic Connection" << std::endl;
    ULONG deviceId = 0;
    J2534_Status status = fpOpen(nullptr, &deviceId);
    std::cout << "PassThruOpen returned: " << status << ", DeviceID: " << deviceId << std::endl;

    ULONG channelId = 0;
    status = fpConnect(deviceId, 6, 0, &channelId); // ISO15765 protocol
    std::cout << "PassThruConnect returned: " << status << ", ChannelID: " << channelId << std::endl;

    // Test 2: Message Writing and Reading
    std::cout << "\nTest 2: Message Write/Read" << std::endl;
    PASSTHRU_MSG msg = {};
    msg.ProtocolID = 6;
    msg.RxStatus = 0;
    msg.TxFlags = 0;
    msg.Timestamp = 0;
    msg.DataSize = 3;
    msg.Data[0] = 0x1A;
    msg.Data[1] = 0x2B;
    msg.Data[2] = 0x3C;

    ULONG numMsgs = 1;
    status = fpWriteMsgs(channelId, &msg, &numMsgs, 1000);
    std::cout << "PassThruWriteMsgs returned: " << status << ", NumMsgs: " << numMsgs << std::endl;

    // Wait for fake response
    std::this_thread::sleep_for(std::chrono::milliseconds(200));

    // Read responses
    PASSTHRU_MSG rxMsgs[10];
    numMsgs = 10;
    status = fpReadMsgs(channelId, rxMsgs, &numMsgs, 1000);
    std::cout << "PassThruReadMsgs returned: " << status << ", NumMsgs: " << numMsgs << std::endl;
    
    for (ULONG i = 0; i < numMsgs; i++) {
        std::cout << "Received msg[" << i << "]: " << hexDump(rxMsgs[i].Data, rxMsgs[i].DataSize) << std::endl;
    }

    // Test 3: Message Filtering
    std::cout << "\nTest 3: Message Filtering" << std::endl;
    PASSTHRU_MSG maskMsg = {}, patternMsg = {};
    maskMsg.Data[0] = 0xFF;
    patternMsg.Data[0] = 0x1A;
    
    ULONG filterId = 0;
    status = fpStartMsgFilter(channelId, 0x00000001, &maskMsg, &patternMsg, nullptr, &filterId); // PASS_FILTER = 0x00000001
    std::cout << "PassThruStartMsgFilter returned: " << status << ", FilterID: " << filterId << std::endl;

    // Test 4: IOCTL Testing
    std::cout << "\nTest 4: IOCTL Testing" << std::endl;
    unsigned char outputBuffer[256];
    ULONG bytesReturned = 0;

    // Test fake IOCTL 0x8001
    status = fpIoctl(channelId, 0x8001, nullptr, 0, outputBuffer, sizeof(outputBuffer), &bytesReturned);
    std::cout << "PassThruIoctl(0x8001) returned: " << status << ", Bytes: " << bytesReturned << std::endl;
    if (bytesReturned > 0) {
        std::cout << "IOCTL Data: " << hexDump(outputBuffer, bytesReturned) << std::endl;
    }

    // Wait to see periodic messages
    std::cout << "\nWaiting for periodic messages..." << std::endl;
    std::this_thread::sleep_for(std::chrono::milliseconds(1000));
    
    numMsgs = 10;
    status = fpReadMsgs(channelId, rxMsgs, &numMsgs, 1000);
    std::cout << "PassThruReadMsgs returned: " << status << ", NumMsgs: " << numMsgs << std::endl;
    
    for (ULONG i = 0; i < numMsgs; i++) {
        std::cout << "Received msg[" << i << "]: " << hexDump(rxMsgs[i].Data, rxMsgs[i].DataSize) << std::endl;
    }

    // Cleanup
    status = fpDisconnect(channelId);
    std::cout << "\nPassThruDisconnect returned: " << status << std::endl;
    
    status = fpClose(deviceId);
    std::cout << "PassThruClose returned: " << status << std::endl;

    FreeLibrary(hDll);
    return 0;
}