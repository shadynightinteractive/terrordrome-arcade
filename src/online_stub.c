/*
 * online_stub.c - TERRORDROME ARCADE: the original netplay (DirectPlay, attic/online.c) is not part of
 * the arcade build.  These stand-ins keep the engine's calls; netplay is simply never active, so the
 * game never loads dplayx.dll.
 */
#include "kgt.h"

void vOnlineBroadcastInput(DWORD dwInput)
{
    (void)dwInput;
}

int iOnlineProcessReceivedMessages(void)
{
    return 0;                   /* no messages: the main loop goes on */
}

int iInitOnline(void)
{
    return 1;
}

int iOnlineCloseSession(void)
{
    return 0;
}

void vSpawnOnlineDialog(HINSTANCE hInstance, HWND hWnd)
{
    (void)hInstance;
    (void)hWnd;
}
