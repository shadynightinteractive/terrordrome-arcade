/*
 * protos.h - prototypes of the functions called across translation units, grouped by the file
 * that defines them.  Each file also declares its own file-local prototypes (and some extra
 * cross-file ones) in its "externs not (yet) in globals.h / protos.h" block.  The parameter names
 * are those of the definitions.
 */
#ifndef PROTOS_H
#define PROTOS_H

/* online.c - DirectPlay netplay */
void vOnlineShowError(LPCSTR szText);
int iFindOnlinePlayerSlotById(DPID dpid);
int iFindFreeOnlinePlayerSlot(void);
int iAllocOnlinePlayerSlot(DPID dpid);
void vDpSendToAllGuaranteed(LPVOID pData, DWORD dwSize);
void vDpSendToPlayerGuaranteed(DPID dpidTo, LPVOID pData, DWORD dwSize);
void vDpSendToAll(LPVOID pData, DWORD dwSize);
void vOnlineBroadcastInput(DWORD dwInput);
int iOnlineProcessReceivedMessages(void);
void vSendOnlineChatMessage(char *szText);
int iEnumDirectPlayServiceProviders(void);
int iInitOnline(void);
int iOnlineCloseSession(void);
int iOnlineEnumSessions(void);
void vOnlineAnnouncePlayerAndSetTitle(char *szSessionName);
int iOnlineHostSession(void);
int iOnlineJoinSession(int iSession);
BOOL CALLBACK iOnlineDlgProc(HWND hDlg, UINT uMsg, WPARAM wParam, LPARAM lParam);
void vSpawnOnlineDialog(HINSTANCE hInstance, HWND hWnd);
void vGetLocalHostIpAddress(void);

/* main.c - memory, sound, KGT file loading */
void vMemzero(void *pAddress, int iSize);
void vSetupDsound(void);
void vReleaseDsound(void);
void vStopAndResetAllWavs(void);
void vStopMidi(void);
void vStopCdAudio2(void);
void vHandlePlayingSingleSound(kgtSound *pSound);
void vHandleStoppingAllWavs(int iSoundKind);
void vFreeKgtCore(kgt_core *pCore);
int bReadKgtCore(kgt_core *pCore, HANDLE hFile);
int iClearCharacterFile(int iPlayerIdx);
int iOpenCharacterFile(int iPlayerIdx, int iCharacterIdx);
int iClearKgtSystemFile(void);
int iOpenKgtSystemFile(char *szFile);
int iClearDemoFile(void);
int iOpenDemoFile(int iDemo);
int iClearStageFile(void);
int iOpenStageFile(int iStage);

/* config.c - warning box and ini files */
void vSpawnTaskModalWithWarning(char *szText);

/* debug.c - on-screen debug log */
int iSetDebugInfo(char *szText, int iColor);

/* cdaudio.c (CD tracks through MCI) and midi.c (MIDI through the MCI sequencer) */
void vStopAndCloseCdAudio(void);
void vStopCdAudio1(void);
void vStopAndCloseMidi(void);
void vLoadsoundFromDisc(int iTrack, int bLoop);
void vWriteAndPlayMidFile(kgtSound *pSound);

/* dsutil.c - DirectSound helpers (DirectX SDK sample) */
kgtWav *kgtwBuildWav(LPDIRECTSOUND pDirectSound, void *pWaveData, int iConcurrent);
void vFreeKgtWav(kgtWav *pWav);
LPDIRECTSOUNDBUFFER kgtdxReturnSoundBuffer(kgtWav *pWav);
int iStopAndResetWav(kgtWav *pWav);

/* resources.c - the resources compiled in as C data (this branch has no .rsrc section) */
const void *pLockEmbeddedResource(LPCSTR szName, LPCSTR szType, DWORD *pdwSize);
HICON hLoadEmbeddedIcon(LPCSTR szName);
HMENU hLoadEmbeddedMenu(LPCSTR szName);
INT_PTR iEmbeddedDialogBoxParamA(HINSTANCE hInstance, LPCSTR szTemplate, HWND hWndParent, DLGPROC pfnDialog, LPARAM lParam);

/* arcade.c - the arcade-cabinet layer (TERRORDROME ARCADE) */
void vArcadeTick(void);
void vArcadeDraw(void);
int iArcadeFilterInput(int iSlot, int iInput);
int iArcadeIsDemoFight(void);
int iArcadeDemoFightOver(void);
int iArcadeForceContinue(void);
int iArcadeSkipBootLogos(void);
int iArcadeSkipOpening(void);
int iArcadeSkipStoryDemos(void);
void vArcadeLadderCleared(void);
int iArcadeCpuLevel(int iLevel);
int iArcadeRoundTime(int iSeconds);
int iArcadeRoundsToWin(int iRounds);
int iArcadeSkipModeSelect(kgtStoryEntry *pEntry);
void vArcadeOverrideImages(kgt_core *pCore, const char *szKind, const char *szName);

/* mech.c - optional fighting-mechanics fixes (TERRORDROME ARCADE, [Mech] in game.ini) */
extern int giMechInputLeniency, giMechButtonSync, giMechBufferHitstop, giMechNoRepeatFire;
extern int giMechJuggleLimit, giMechComboMaxHits;
extern DWORD gdwMechTick;
extern BYTE gcMechFrozen[8][1024];
extern int giMechUsedCmd[8], giMechCandCmd[8], giMechAirHits[8];
extern DWORD gdwMechUsedTick[8], gdwMechCandTick[8];
void vMechEnsureInit(void);
void vMechTick(void);
DWORD dwMechTickOfPos(int iPos);
void vMechCommitCommand(int iPlayer);
int bMechButtonsTogether(const DWORD *pInputs, int iPos, int iButtons);
int iMechScalePower(int iBase, int iScaled, int iCharRev, int iCombo);
int bMechRefuseHit(kgtEngineObject *pTarget);
int bMechThrowProtected(kgtEngineObject *pTarget);
int bMechAirOverhead(kgtEngineObject *pAttacker);
int bMechCpuReadsMixup(void);
int iMechChip(kgt_character_struct *pTarget, int iDamage);
int iMechHitstunExtra(kgtEngineObject *pObj);
void vMechResetPlayer(int iPlayer);
extern int giMechOnlyMultiButton;
int bMechMultiButton(int wInput);
int iMechButtonSyncGrace(int iPlayer);
extern int giMechBlockBreak, giMechJugglePct, giMechCornerOut, giMechThrowEscape, giMechNoThrows, giMechNoBlock;
void vMechCornerPressure(kgtEngineObject *pObj, kgtEngineObject *pTarget);
int bMechBlockBreaks(kgt_character_struct *pTarget, int iChip);
int bMechNoBlock(void);
int iMechJuggleDamage(int iDamage, int bJuggled);
int bMechThrowRefused(kgtEngineObject *pObj, kgtEngineObject *pTarget);
/* arcade.c / brain.c - UMK3 additions */
int iArcadeBrainGuard(int iSlot);
void vArcadeBrainHit(int iVictim, kgtEngineObject *pAttacker);
void vArcadeThrowLanded(int iThrower);
void vArcadeSndContext(kgtEngineObject *pObj, kgtSound *pSound);
kgtSound *pArcadeSoundSwap(kgtSound *pSound);

/* snd.c, plat.c, video.c - the modern platform layer (TERRORDROME ARCADE) */
int iSndInit(void);
void vSndPlayWav(kgtWav *pWav, int bLoop);
void vSndSetNext(int iPan, int iOwner, int bVoice);
void vSndStopAll(void);
void vSndSetVolumes(int iMaster, int iMusic, int iSfx);
kgtWav *kgtwBuildWavFromFileSdl(const char *szFile);
void vPlatLog(const char *szFmt, ...);
void vPlatInitSdl(void);
void vPlatInitDisplay(HWND hWnd, int bFull);
int bPlatPresent(void);
void vPlatGdiPresent(HDC hFrameDc);
void vPlatToggleFullscreen(void);
void vPlatWindowStyle(HWND hWnd, int bFull);
int iPlatIsFullscreen(void);
void vPlatShutdown(void);
void vPlatSetDisplay(int iMode, int iScan, int iMask, int iGlow, int iBright, int iCurve, int iTilt, int iShape, int iRes43, int iSize, int iRoyaleFit);
void vPlatActivate(int bActive);
/* widescreen (plat.c): the frame buffer is giFbW x 480; the 640-wide game screen sits at giWideOff in it */
extern int giFbW;        /* frame buffer width: 640 (4:3), 720 (3:2), 768 (16:10), 854 (16:9), 1120 (21:9) */
extern int giWideOff;    /* (giFbW - 640) / 2 */
extern int giDrawDX;     /* added to every x drawn (giWideOff; 0 while a stretched picture is drawn) */
extern int giWideAdj;    /* extra shift of the camera-relative things in a fight (the wide view of the stage) */
extern int giClipL, giClipR;   /* columns drawn into: the whole frame in a fight, the middle 640 elsewhere */
extern int giWideFight;  /* a stage is on screen: the wide view */
void vPlatWideInit(int iWidth);
void vPlatWideFrame(int bFight, int iCameraX);
extern int giWideWanted;
void vPlatWideRequest(int iWidth);
void vPlatWideApply(void);
int iArcadeWideWidth(void);
int iArcadeClearFirst(void);
int iArcadeSmooth(void);
void vEngineFlushCaches(void);
extern char gszSubFighters[16], gszSubStages[16], gszSubScreens[16];   /* main.c */
/* icon.c */
int iIconMake(const kgtImageHeader *pHeader, const BYTE *pPalette, const char *szFile);
void vIconUse(HWND hWnd, const char *szFile);
int iArcadeDemoThere(int iDemo);
void vArcadeScoreHit(int iSlot, int iTargetSlot, int iDamage, int bGuard, int iCombo);
void vArcadeRoundWon(int iSlot);
void vArcadeHitFx(kgtEngineObject *pObj, kgtEngineObject *pOther, int iDamage, int iHitX, int iHitY);
int iArcadeFinishIntercept(kgt_character_struct *pChar);
void vArcadeKoFx(void);
void vPlatSetShake(int dx, int dy);
int iArcadeScaleDamage(int iDamage, int iPower);
int iArcadeCpuRest(int iTimer);
int iArcadeCpuMaxAttacks(void);
int iArcadeUppercutJunction(kgtEngineObject *pObj, kgtEngineObject *pOther, int iJunction, int bGuard);
int iArcadeUppercutDamage(kgtEngineObject *pOther, int iDamage);
int iArcadeCpuSkipsCommand(kgt_character_struct *c, int iCommand);
int iArcadeBrain(int iPlayerIdx);
void vArcadeDrawLayer(int iLayer);
void vArcadeLadderOrder(void);
int iArcadeWakeGuard(int iSlot);
int iArcadeHideObj(kgtEngineObject *p);
int iArcadeBonusClash(kgtEngineObject *a, kgtEngineObject *b, int iPowA, int iPowB);
int iArcadeBloodOwnId(kgtEngineObject *p);
int iArcadeInvulnerable(kgtEngineObject *pObj);
int iArcadeCameraY(int iY0, int iY1, int iCur);
int iArcadeCamHold(void);
void vPlatPollPads(void);
int iPlatPadInput(int iPlayer, int bUnflipped);
int bPlatPadStart(int iPlayer);
int bPlatPadCoin(int iPlayer);
int iPlatPadCount(void);
const char *szPlatPadName(int iPlayer);
int iPlatPadAnyButton(int iPlayer);
const char *szPlatPadButtonName(int iPlayer, int b);
void vPlatSetPadSwap(int bSwap);
extern int giPadMap[2][8];
int bVideoDraw(const char *szFile);
void vVideoStop(void);
void vVideoShutdown(void);
int iArcadeWindowed(void);
int iArcadeTickFrozen(void);
void vArcadeShutdown(void);

#endif
