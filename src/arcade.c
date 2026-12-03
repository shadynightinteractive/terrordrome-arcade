/*
 * arcade.c - TERRORDROME ARCADE: the arcade-cabinet layer added on top of the 2D Fighter Maker 2nd
 * engine (not part of the original program).
 *
 *   - coins and credits (coin keys / joystick buttons, coins per credit, free play)
 *   - "INSERT COIN" / "PUSH START" gating: nothing can be started without a credit; START (not the
 *     menu buttons) starts the arcade ladder (the engine's story mode) for that player
 *   - attract mode: the title, the opening demo and CPU-vs-CPU demo fights take turns while nobody
 *     plays; a coin or START returns to the title
 *   - continue: every lost fight goes to the continue screen, which counts down; START with a
 *     credit continues, the time running out shows GAME OVER and returns to the attract mode
 *   - no pausing / quitting a game from the pad (arcade rules)
 *
 * Hooks in the engine (marked "ARCADE" there):
 *   main.c   vGameLoop:          vArcadeTick() after every vGetPlayerInputs()
 *   main.c   vHandleDrawing:     vArcadeDraw() just before the frame is shown
 *   input.c  vGetPlayerInputs:   every slot's input goes through iArcadeFilterInput()
 *   engine.c vjmpHandleBattleState: CPU-vs-CPU in a demo fight, iArcadeDemoFightOver() at the end of
 *            a versus match, iArcadeForceContinue() for every lost story fight
 *
 * Settings: section [Arcade] of game.ini next to the exe (written with the defaults on first start),
 * edited in game with the operator menu (F2, MAME-style "service mode"); bookkeeping in [Bookkeeping].
 */
#include "kgt.h"
#include <psapi.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include <ctype.h>
#include "arcade_font.h"

#define gkgtEngineObjects BSS(kgtEngineObject[1024], gkgtEngineObjects)
#define gpkgtCurrentEngineObject BSS(kgtEngineObject *, gpkgtCurrentEngineObject)
#define gkgtGameState BSS(kgtGameState, gkgtGameState)
#define gcKeyState BSS(BYTE[256], gcKeyState)
#define gpFrameBits BSS(void *, gpFrameBits)
#define WCAMX (BSS(int, giCameraX) - giWideAdj)    /* widescreen: the camera of the wide view, for drawing things of the stage */
#define giScreenMode BSS(int, giScreenMode)
#define gszCurrentDirectory BSS(char[256], gszCurrentDirectory)
#define giStoryModePlayerIdx BSS(int, giStoryModePlayerIdx)
#define giStoryModeSide BSS(int, giStoryModeSide)
#define giCurrentStoryStep BSS(int[2], giCurrentStoryStep)
#define gbStoryMode BSS(int, gbStoryMode)
#define giStoryModeCurrentRound BSS(int, giStoryModeCurrentRound)
#define giStoryWinsP1 BSS(int, giStoryWinsP1)
#define giStoryWinsP2 BSS(int, giStoryWinsP2)
#define giConfigTestplayStageNb BSS(int, giConfigTestplayStageNb)
#define giConfigNumberOfRounds BSS(int, giConfigNumberOfRounds)
#define giConfigTestplayJoystick BSS(int, giConfigTestplayJoystick)
#define gcJoystickButtons BSS(BYTE[2][7], gcJoystickButtons)
#define giDemoTime BSS(int, giDemoTime)
#define gcKeyboardControlsSets BSS(BYTE[2][17], gcKeyboardControlsSets)
extern int giMechInputLeniency, giMechButtonSync, giMechBufferHitstop, giMechNoRepeatFire;
extern int giMechComboScaleStart, giMechComboScaleStep, giMechJuggleLimit, giMechComboMaxHits;
extern int giMechHitstunDecayRate, giMechAirOverhead, giMechChipNoKO, giMechThrowProtect, giMechCpuReadMixups;
void vSaveGameConfig(void);
void vLoadGameConfig(void);
static WORD wColor(int r, int g, int b);
static void vFill(int x, int y, int w, int h, WORD col, int bHalf);
static void vText(const char *sz, int x, int y, int s, int r, int g, int b);
static int iTextWidth(const char *sz, int s);
static void vUpper(char *d, const char *s, int iMax);
static int bNameOk(const char *sz);
static int bFileThere(const char *szName, const char *szExt);
/* UMK3 additions (after the MK style section) */
static void vUmkTick(kgtEngineObject *pBattle);
static void vUmkDraw(void);
static void vUmkHit(kgtEngineObject *pObj, kgtEngineObject *pOther, int iDamage, int bUpper);
static int iSysSound(const char *szName);
static void vPlaySysSound(const char *szName);
static kgtWav *pGameFileSound(const char *szName, const char *szExt, const char *szSound);
static int giAdapt, giLossRow;          /* CPU ADAPTS: difficulty steps from the round results */
static int gbFatDemo, giDemoCount;      /* this demo fight is a FATALITY DEMONSTRATION */
static int giTowerRun = -1, giTower = 2, giTowerSel, giTowerTicks;  /* CHOOSE YOUR DESTINY */
static int gbKodeThrowsOn, gbKodeDark, gbKodeSilent, gbKodeRun, giKodePower[2];   /* Kombat Kodes in effect */
static int iStageFatKind(void);
static int gbStageFat;                  /* the running fatality is the stage's own (no winner's art / sounds) */
static void vPlayStageSound(const char *szWords);
static int giKodeTicks;
static void vKodesOff(void);
static void vKodeStart(void);
static int bKodeTick(void);
static void vDrawKode(void);
static void vTowerSkip(void);
static void vDrawTower(void);
static int giHiShowTicks, giEntrySide, giBonusTicks, giClearBonusSide;
static void vHiReset(void);
static void vScoreRunStart(int iSide);
static void vScoreContinue(int iSide);
static void vScoreRunEnd(int iSide);
static void vScoreLadderCleared(void);
static int bEntryTick(const int *aiRawNew, const int *abStart);
static void vDrawScoreHud(void);
static void vDrawHiTable(void);
static void vDrawEntry(void);
static void vMkEndFinish(void);
static int bMkInputBlocked(int iSlot);
static void vMkTick(void);
static void vMkDraw(void);
static void vUppercutTick(void);
static int iMkFilterFinisher(int iSlot, int iInput);
static int iSuperKind(kgt_character_struct *c, int iCmd);
static int iBurnSet(kgt_character_struct *vc);
static int giBurnShow;
static void vBurnStart(kgt_character_struct *wc, kgtEngineObject *wo, kgt_character_struct *vc, kgtEngineObject *vo);
static void vBurnTick(void);
static int iVisMidX(kgt_character_struct *c, kgtEngineObject *o);
static void vBeeTick(void);
static void vBeeInit(int iFromX, int iFromY, int iVicX, int iGy, int iH, int iDir);
static void vGibTick(void);
static void vHeadlessTick(void);
static int bMoveFat(kgt_character_struct *wc);
static void vMoveFatGo(kgt_character_struct *wc, kgtEngineObject *wo, kgt_character_struct *vc, kgtEngineObject *vo);
static void vMoveFatTick(void);
static void vSphereDraw(void);
static void vFatModeTick(kgtEngineObject *pBattle);
static void vQaTick(int abStart[2]);
static int bQaOn(void);
static int bQaStart(int c);
static int iQaInput(int iSlot, int iInput);
static void vSawTick(void);
static void vChainTick(void);
static int giHeadless, giHeadSlot = -1, giHeadT;
static void vPinStep(kgtEngineObject *o, kgt_character_struct *c, int sk, int iStep);
static int iEntryStep(kgt_character_struct *c, int iSkill);
static int iNthImgStep(kgt_character_struct *c, int sk, int n);
static int iHeadSkill(kgt_character_struct *c);
static void vKillDuplicateHeads(int v, int h);
static kgtEngineObject *gpHead;
static int giLift, giSphShow, giBees, giBeeOut, giBeeLeave;
static int giFunFX, giFunFY, giFunVX, giFunVY, giFunR;
#define BEE_N 26000
#define BEE_BODY 9000                   /* (the first ones cover the victim) */
static short gaBeeX[BEE_N], gaBeeY[BEE_N], gaBeeHX[BEE_N], gaBeeHY[BEE_N];
static void vPinImg(kgtEngineObject *o, kgt_character_struct *c, int sk, int iImg);
static int giFrontLayer = -1, giGibBack = -1, giGibFront = -1;   /* (the pieces' layers, fixed while they lie there) */
static int iGibFatality(kgt_character_struct *wc);
static int bGibsFor(kgt_character_struct *vc);
static void vGibStart(int iKind, kgt_character_struct *wc, kgtEngineObject *wo, kgt_character_struct *vc, kgtEngineObject *vo);
static int iFindSkillLike(kgt_character_struct *c, const char *const *aszNames);
static kgtEngineObject *pSpawnSkillObj(int iSlot, int iSkill, int iStep, int x, int y, int bFlip, int iDepthAdd);
#define GIB_MAX 40
typedef struct {
    int iSet, x, y, vx, vy, ang, vang, bFlip, bLive, bRest, r;   /* x, y, vx, vy: stage pixels * 256 */
    int iChain;                                                    /* >= 0: dragged away on that chain */
    int iGy;
    int bBehind;                                                   /* drawn behind the fighters even in the air */
    int bChunk, bSplat;                                            /* a flesh chunk; splatted flat on the floor */
    int iPct;                                                      /* drawn at this size (0 = 100) */
    int w, h, bFlat, bLanding, iTarget;                            /* bFlat: comes to rest lying flat */
    int bZone, xLo, xHi;                                           /* (the head) kept between these, on the screen */
    int iRelease;                                                  /* chained: ticks until the hook tears loose and it drops */
} Gib;
static void vGibParts(int v, int aiSet[7]);
static Gib *pGibAdd(int iSet, int x, int y, int vx, int vy);
static void vGibChunks(int n, int x, int y, int iSpread);
static void vHeadZone(Gib *g, int vx);
static void vGibPoint(int k, int vx, int *px, int *py);
static Gib gaGib[GIB_MAX];
static int giGibN, giGibV = -1, giGibBloodT;
#define CHAIN_MAX 8
typedef struct { int ax, ay, hx, hy, ox, oy, t0, bOn, bHooked, iGib; } Chain;  /* anchor, hook (stage px; o = offset from the body) */
static Chain gaChain[CHAIN_MAX];
static int giChainN;
static const char *gszFatName = "";
static int giPinX, giPinVX, giGibH, giGibGy, giGibDir;
int iArcadeSkipCommand(int iPlayer, int iCmd);
void vAddToSpecialGauge(int iPlayerIdx, int iAdd);
static void vSuperFlashTick(int bFight);
static int giSupFlash;
static int iMkFilterTaunt(int iSlot, int iInput);
static int iMkFilterTeleport(int iSlot, int iInput);
static int iPlayCharSound(int iSlot, const char *szWords, int bRandom);
#define vPlayCharSound(s, w, r) ((void)iPlayCharSound(s, w, r))
static void vFinisherTick(void);
static void vForceFatality(void);
static int iFindCmdSkill(kgt_character_struct *c, const char *szPrefix, int *piButtons);
static void vTeleportTick(void);
static int giFinisherReq, gbFinisherStarted, giWinnerCpuWas, gbFinishDone;
static int giLadderRun, giFinishReady, giSettle, giSettleOk;
static int giFatIntro, giDimPct, giDimLayer = -1, giFinStall, giFinSkill = -1;
static int giSubSkill[2] = {-1, -1}, gbSubActive[2];
static int giFinChoice;                 /* 1 the character's own Finisher, 2 the custom one (kick) */
static int giCust, giCustT;             /* custom fatality running (1 = Freddy's worm), its ticks */
static kgtEngineObject *gpWorm;
static int gbBodyGone[2];               /* the loser was swallowed: his body stays hidden */
static int gbWinHidden[2];              /* the winner teleported away */
static int bCustomFatality(kgt_character_struct *c);
static void vCustomStart(kgt_character_struct *wc, kgtEngineObject *wo, kgt_character_struct *vc, kgtEngineObject *vo);
static void vCustomTick(void);
static void vUpperSubTick(int iSlot);
static void vSuperJumpTick(int iSlot);
static void vSuperJumpInput(int iSlot, int iInput);
static void vWakeTick(void);
static void vBonusTick(kgtEngineObject *pBattle);
static void vBonusDraw(void);
static int bBonusFight(void);
static int iZminiSlot(void);
static int giZInvul, gbBonusOver;
static int bIsUppercut(kgtEngineObject *pObj);
#define FAT_INTRO_TICKS 150
#define FAT_DIM 42
static void vPlayTauntSound(int iSlot);
static void vSelectTick(kgtEngineObject *pSelect);
static void vStageSelTick(void);
static void vDrawStageSel(void);
static int gbStageSel, gbSelAuto, giSelTicks;
static kgtEngineObject *gpSelObj;
#define CONT_NUM_Y 170
void vArcadeKoFx(void);

int iTranslateKeyPress(int iController, int iPlayer);
int iKgtDecompress(BYTE *pDst, BYTE *pSrc, int iSrcLen);
void vResetObjectsAndSpeed(void);
kgtEngineObject *kgtoNewEngineObject(int iJumpIdx, int iDepth, int iPosX, int iPosY);
void vProgressStoryMode(void);
void vHandleStoppingAllWavs(int iSoundKind);
void vAddToHealth(kgt_character_struct *pChar, int iLifeAdd);

#define IN_DIRS     0x00f
#define IN_BACK     0x001
#define IN_FORWARD  0x002
#define IN_UP       0x004
#define IN_DOWN     0x008
#define IN_BUTTONS  0x3f0
#define IN_PAUSE    0x400
#define TICKS       100         /* engine ticks per second */

/* ---- settings ------------------------------------------------------------------------------- */
typedef struct {
    int bEnabled;
    int bFreePlay;
    int iCoinsPerCredit;
    int iMaxCredits;
    int iContinueSeconds;
    int bContinueOnAnyLoss;
    int iAttractTitleSeconds;
    int bAttractDemoFights;
    int iDemoFightLength;       /* 0 = the whole match, else 30-second steps */
    int iDemoFightRounds;       /* rounds to win in a demo fight */
    int bContinueKeepsScore, bShowHiScores;
    int bMkImpact, bMkFinish, bMkToasty, bMkRun;   /* MK style (finish / toasty: removed, kept 0) */
    int bMkUppercut, bMkTaunt, bMkTeleport, bCpuNoDodge, bCpuBrain;
    int iBlood;                 /* 0 the game's own, 1 more, 2 Mortal Kombat, 3 buckets */
    int bSuperJump;             /* Marvel vs Capcom super jump: down, up */
    int bSupers;                /* one super bar, MvC inputs (QCF / QCB + LP + HP), no Finisher in fights */
    int bTestBonusFirst;        /* (testing) the zombie bonus fight first */
    int bFatalityMode;          /* (testing) every fight starts at FINISH HIM on the opponent */
    int bEndingMode;            /* (testing) the arcade ladder is one fight long: win it -> the ending */
    int iDamagePct;             /* attack damage, percent of the game's own */
    int iCpuPace;               /* 0 original, 1 normal, 2 relaxed: rest after each CPU attack string */
    int iCpuCombo;              /* attacks in one CPU string: 0 original, else at most this many */
    int iCoinKey[2], iStartKey[2];
    int iCoinJoyButton[2];      /* -1 = none */
    int bAllowPause;
    int bShowCredits;
    int bSkipBootLogos;
    int bSkipOpening;
    int bButtonsStart;
    int aiTitleHideSkills[16];  /* demo skills of the title to hide (the mode menu art); -1 = end */
    int bTitleHideCursor;
    char szCoinSound[MAX_PATH];
    /* operator settings (operator menu) */
    int iDifficulty;            /* 1-8 */
    int iRounds;                /* rounds to win, 0 = as the game sets it */
    int iVsRounds;              /* rounds to win in a versus match */
    int bLadderRamp;            /* MK style: early fights easy, harder up the ladder */
    int iSelectSeconds;         /* character / stage select time limit, 0 = none */
    int iRoundTime;             /* index into gaiRoundTimes, 0 = as the game sets it */
    int bContinue;              /* continues allowed */
    int bStoryDemos;            /* story intros / endings */
    int bSkipModeSelect;        /* skip Terrordrome's difficulty picker */
    int iVolMaster, iVolMusic, iVolSfx;
    int bAttractSound;
    int bTitleVideo;
    int iCrtMode, iScan, iMask, iGlow, iBright, iCurve, iTilt, iScreenSize;
    int iRoyaleFit;              /* CRT Royale: 0 pixel perfect, 1 full screen */
    int bSmooth;                 /* motion smoothing: each frame drawn for an evenly advancing moment between two ticks */
    int bVignette;               /* stage framing vignette border (1 ON, 0 OFF) */
    int iWide;                   /* picture shape: 0 4:3, 1 3:2, 2 16:10, 3 16:9, 4 21:9, 5 as the monitor */
    int iShape, iRes43;          /* screen shape (0 16:9, 1 4:3 TV), 4:3 full-screen resolution */
    int bWindowed;
    int iServiceKey;
    int bPadSwap;
    int bMechInput, bMechScaling, bMechInfinite, bMechOverhead, bMechChipKO, bMechThrowProt;
    /* UMK3 additions */
    int bCpuLearn, bCpuAdapt;   /* CPU remembers what hits it / difficulty follows each round */
    int bTowers;                /* CHOOSE YOUR DESTINY: novice / warrior / master ladder */
    int bMechBlockBreak, iJuggleDmg, bMechCornerOut, bMechThrowEscape;
    int iFinishSecs;            /* FINISH HIM: seconds to start the fatality */
    int iFatalityInput;         /* 0 EASY (single button), 1 NORMAL (classic MK directional + button commands) */
    int bStageFat;              /* stage fatalities (HEAVY PUNCH at FINISH HIM on a few stages) */
    int iShakeStyle;            /* 0 any direction, 1 MK (up and down) */
    int bKodes;                 /* Kombat Kodes on the versus screen */
    int bComboPct;              /* "N HITS / X%" after a combo */
    int bMkMsgs;                /* winning streak, throw ratings */
    int bMkVoice;               /* announcer extras: "<fighter> wins", KO variety, danger, crowd lines, clock */
    int bSndPan;                /* stereo panning by the fighters' positions */
    int bFatDemo;               /* attract mode: fatality demonstrations */
} ArcadeSettings;
static const int gaiJugglePct[4] = { 100, 75, 50, 25 };

#define RES43_COUNT 6
static ArcadeSettings S;
static const int gaiRoundTimes[] = { 0, 30, 45, 60, 75, 90, 99 };
#define ROUND_TIMES 7

/* ---- state ---------------------------------------------------------------------------------- */
enum { PH_BOOT, PH_ATTRACT, PH_DEMO_FIGHT, PH_SELECT, PH_PLAYING, PH_CONTINUE, PH_GAMEOVER, PH_MENU, PH_ENTRY };

/* challenger: a second player joined a one-player game; the versus match decides who goes on */
static int gbChallenge;                 /* a challenger match (select or fight) is running */
static int giChallengeBanner;           /* ticks left of "HERE COMES A NEW CHALLENGER" */
static int giLadderPlayer;              /* controller that was playing the ladder */
static int giLadderChar;                /* its character file */
static int giLadderColor;
static int giLadderStep;                /* story step it was on */
static int giChallengeSavedStage;
static int gbChallCont;                 /* after a challenger match: the loser's CONTINUE? count */
static int giChallWinner;               /* side that won the challenger match */
static int giPendingStart = -1;         /* a start pressed during a demo fight: that side starts at the title */
static int gbPrevF12, gbPrevF10, gbPrevF9;
/* F10 probe of the title demo: reload the title once per demo object, hide that object, screenshot */
static int giProbe = -2;                /* -2 off; -1 baseline; k = object k hidden */
static int giProbeWait;

static int gbInit;
static int giPhase;
#define gshSysVars BSS(short[16], gshSystemVariables)
char gszCrashDir[MAX_PATH];
void vCrashInstall(void);
static int giCredits, giCoins;
static DWORD gdwFrame;                  /* ticks since start */
static int gbCoinHeld[2], gbStartHeld[2];
static int giRaw[2], giRawLast[2];      /* unfiltered input words of slots 0 / 1 */
static int giIdleTicks, giAttractCycle;
static int gbDemoFight, giDemoTicks;
static int gbDemoDone;                  /* a demo fight just ended by itself: the high scores next */
static int giSavedStage, giSavedRounds;
static kgtEngineObject *gpContinueObj;
static int giContinueTicks, giGameOverTicks;
static int giCreditFlash;
static int giClearBanner;
static int giTitleStep;
static int gbVideoBroken, gbVideoOn;
static int giBkCoins, giBkGames, giBkContinues, giBkChallenges, giBkMinutes;
static int giBkPicks[50];               /* times each fighter (system list) was picked */
static int gbPickPending;               /* a select screen was seen: count the picks when the fight starts */
static DWORD gdwPlayTicks;

/* ---- helpers -------------------------------------------------------------------------------- */
static void vIniPath(char *szPath)
{
    sprintf(szPath, "%s\\game.ini", gszCurrentDirectory);
}

static int iIniInt(const char *szIni, const char *szKey, int iDefault)
{
    char szBuf[64];
    /* write the default the first time so the operator can find and edit it */
    if (GetPrivateProfileStringA("Arcade", szKey, "", szBuf, sizeof(szBuf), szIni) == 0) {
        sprintf(szBuf, "%d", iDefault);
        WritePrivateProfileStringA("Arcade", szKey, szBuf, szIni);
        return iDefault;
    }
    return atoi(szBuf);
}

static void vLoadSettings(void)
{
    char szIni[300];
    char szBuf[MAX_PATH];

    vIniPath(szIni);
    S.bEnabled = iIniInt(szIni, "Enabled", 1);
    S.bFreePlay = iIniInt(szIni, "FreePlay", 0);
    S.iCoinsPerCredit = iIniInt(szIni, "CoinsPerCredit", 1);
    S.iMaxCredits = iIniInt(szIni, "MaxCredits", 9);
    S.iContinueSeconds = iIniInt(szIni, "ContinueSeconds", 10);
    S.bContinueOnAnyLoss = iIniInt(szIni, "ContinueOnAnyLoss", 1);
    S.iAttractTitleSeconds = iIniInt(szIni, "AttractTitleSeconds", 15);
    S.bAttractDemoFights = iIniInt(szIni, "AttractDemoFights", 1);
    S.iDemoFightLength = iIniInt(szIni, "DemoFightTime", 1);     /* 30 s, like the 90s fighters' demo play */
    S.iDemoFightRounds = iIniInt(szIni, "DemoRoundsToWin", 2);
    S.bContinueKeepsScore = iIniInt(szIni, "ContinueKeepsScore", 0);
    S.bShowHiScores = iIniInt(szIni, "ShowHighScores", 1);
    S.bMkImpact = iIniInt(szIni, "MkImpact", 1);
    S.bMkFinish = iIniInt(szIni, "MkFinish", 1);    /* FINISH HIM with the characters' own Finisher */
    S.bMkToasty = 0;
    S.iDamagePct = iIniInt(szIni, "DamagePercent", 180);
    S.iCpuPace = iIniInt(szIni, "CpuPace", 2);
    S.iCpuCombo = iIniInt(szIni, "CpuComboHits", 3);
    S.bMkRun = iIniInt(szIni, "MkRun", 1);
    S.bMkUppercut = iIniInt(szIni, "MkUppercut", 1);
    S.bMkTaunt = iIniInt(szIni, "MkTauntCancel", 1);
    S.bMkTeleport = iIniInt(szIni, "MkFreddyTeleport", 1);
    S.bCpuNoDodge = iIniInt(szIni, "CpuNoDodge", 1);
    S.bCpuBrain = iIniInt(szIni, "CpuSmartAI", 1);
    S.iBlood = iIniInt(szIni, "Blood", 2);
    if (S.iBlood < 0 || S.iBlood > 3) S.iBlood = 2;
    S.bSuperJump = iIniInt(szIni, "SuperJump", 1);
    S.bSupers = iIniInt(szIni, "MvcSupers", 1);
    S.bTestBonusFirst = iIniInt(szIni, "TestBonusFirst", 0);
    S.bFatalityMode = iIniInt(szIni, "FatalityMode", 0);
    S.bEndingMode = iIniInt(szIni, "EndingMode", 0);
    /* virtual-key codes: '5' / '6' for coins, '1' / '2' for start (the MAME convention) */
    S.iCoinKey[0] = iIniInt(szIni, "CoinKey1", '5');
    S.iCoinKey[1] = iIniInt(szIni, "CoinKey2", '6');
    S.iStartKey[0] = iIniInt(szIni, "StartKey1", '1');
    S.iStartKey[1] = iIniInt(szIni, "StartKey2", '2');
    S.iCoinJoyButton[0] = iIniInt(szIni, "CoinJoyButton1", -1);
    S.iCoinJoyButton[1] = iIniInt(szIni, "CoinJoyButton2", -1);
    S.bAllowPause = iIniInt(szIni, "AllowPause", 0);
    S.bShowCredits = iIniInt(szIni, "ShowCredits", 1);
    S.bSkipBootLogos = iIniInt(szIni, "SkipBootLogos", 1);
    S.bSkipOpening = iIniInt(szIni, "SkipOpening", 1);
    S.bButtonsStart = iIniInt(szIni, "ButtonsStart", 1);
    S.bTitleHideCursor = iIniInt(szIni, "TitleHideCursor", 1);
    {
        char szList[256], *p;
        int n = 0;
        if (GetPrivateProfileStringA("Arcade", "TitleHideSkills", "", szList, sizeof(szList), szIni) == 0)
            WritePrivateProfileStringA("Arcade", "TitleHideSkills", "", szIni);
        for (p = strtok(szList, " ,;"); p && n < 15; p = strtok(NULL, " ,;"))
            S.aiTitleHideSkills[n++] = atoi(p);
        S.aiTitleHideSkills[n] = -1;
    }
    S.iDifficulty = iIniInt(szIni, "Difficulty", 4);
    S.iRounds = iIniInt(szIni, "RoundsToWin", 2);
    S.iVsRounds = iIniInt(szIni, "VersusRoundsToWin", 2);
    S.bLadderRamp = iIniInt(szIni, "LadderDifficultyRamp", 1);
    S.iSelectSeconds = iIniInt(szIni, "SelectSeconds", 30);
    S.iRoundTime = iIniInt(szIni, "RoundTime", 0);
    S.bContinue = iIniInt(szIni, "Continue", 1);
    S.bStoryDemos = iIniInt(szIni, "StoryIntrosEndings", 0);
    S.bSkipModeSelect = iIniInt(szIni, "SkipDifficultySelect", 1);
    S.iVolMaster = iIniInt(szIni, "VolumeMaster", 80);
    S.iVolMusic = iIniInt(szIni, "VolumeMusic", 80);
    S.iVolSfx = iIniInt(szIni, "VolumeEffects", 100);
    S.bAttractSound = iIniInt(szIni, "AttractSound", 1);
    S.bTitleVideo = iIniInt(szIni, "TitleVideo", 1);
    S.iCrtMode = iIniInt(szIni, "CrtMode", 2);
    S.iScan = iIniInt(szIni, "CrtScanlines", 70);
    S.iMask = iIniInt(szIni, "CrtMask", 60);
    S.iGlow = iIniInt(szIni, "CrtGlow", 50);
    S.iBright = iIniInt(szIni, "CrtBrightness", 100);
    S.iCurve = iIniInt(szIni, "CrtCurvature", 50);
    S.iTilt = iIniInt(szIni, "CrtTilt", 30);
    S.iScreenSize = iIniInt(szIni, "PictureSize", 100);   /* (the bezel's ScreenSize is no longer used) */
    S.iShape = iIniInt(szIni, "ScreenShape", 0);
    S.iWide = iIniInt(szIni, "WideScreen", 0);
    S.bSmooth = iIniInt(szIni, "MotionSmoothing", 1);
    S.bVignette = iIniInt(szIni, "StageVignette", 1);
    S.iRes43 = iIniInt(szIni, "Res43", 0);
    S.iRoyaleFit = iIniInt(szIni, "RoyaleSize", 1);
    S.bWindowed = iIniInt(szIni, "Windowed", 0);
    S.iServiceKey = iIniInt(szIni, "ServiceKey", VK_F2);
    S.bPadSwap = iIniInt(szIni, "PadSwap", 0);
    S.bMechInput = iIniInt(szIni, "MechInputAssist", 1);
    S.bMechScaling = iIniInt(szIni, "MechComboScaling", 1);
    S.bMechInfinite = iIniInt(szIni, "MechInfiniteProtection", 1);
    S.bMechOverhead = iIniInt(szIni, "MechJumpInsOverhead", 1);
    S.bMechChipKO = iIniInt(szIni, "MechChipKO", 1);
    S.bMechThrowProt = iIniInt(szIni, "MechThrowProtection", 0);
    S.bCpuLearn = iIniInt(szIni, "CpuLearns", 1);
    S.bCpuAdapt = iIniInt(szIni, "CpuAdapts", 1);
    S.bTowers = iIniInt(szIni, "ChooseYourDestiny", 1);
    S.bMechBlockBreak = iIniInt(szIni, "MechBlockBreak", 1);
    S.iJuggleDmg = iIniInt(szIni, "JuggleDamage", 2);
    S.bMechCornerOut = iIniInt(szIni, "MechCornerPushOut", 1);
    S.bMechThrowEscape = iIniInt(szIni, "MechThrowEscape", 1);
    S.iFinishSecs = iIniInt(szIni, "FinishSeconds", 3);
    S.iFatalityInput = iIniInt(szIni, "FatalityInput", 0);
    S.bStageFat = iIniInt(szIni, "StageFatalities", 1);
    S.iShakeStyle = iIniInt(szIni, "ShakeStyle", 1);
    S.bKodes = iIniInt(szIni, "KombatKodes", 1);
    S.bComboPct = iIniInt(szIni, "ComboDamage", 1);
    S.bMkMsgs = iIniInt(szIni, "MkMessages", 1);
    S.bMkVoice = iIniInt(szIni, "MkAnnouncer", 1);
    S.bSndPan = iIniInt(szIni, "StereoPanning", 1);
    S.bFatDemo = iIniInt(szIni, "FatalityDemos", 1);
    {   /* controller buttons: A-F, start, coin per player */
        static const char *aszB[8] = { "A", "B", "C", "D", "E", "F", "Start", "Coin" };
        int pl, k;
        for (pl = 0; pl < 2; pl++)
            for (k = 0; k < 8; k++) {
                char szKey[32];
                sprintf(szKey, "Pad%d%s", pl + 1, aszB[k]);
                giPadMap[pl][k] = iIniInt(szIni, szKey, giPadMap[pl][k]);
            }
    }
#define CLAMP(v, lo, hi) do { if ((v) < (lo)) (v) = (lo); if ((v) > (hi)) (v) = (hi); } while (0)
#define BOOLIFY(v) ((v) = !!(v))
    CLAMP(S.iRounds, 0, 3);
    CLAMP(S.iVsRounds, 1, 3);
    BOOLIFY(S.bLadderRamp);
    CLAMP(S.iSelectSeconds, 0, 60);
    CLAMP(S.iCrtMode, 0, 5);
    CLAMP(S.iScan, 0, 100);
    CLAMP(S.iMask, 0, 100);
    CLAMP(S.iGlow, 0, 100);
    CLAMP(S.iBright, 50, 150);
    CLAMP(S.iCurve, 0, 100);
    CLAMP(S.iTilt, 0, 100);
    CLAMP(S.iScreenSize, 60, 100);
    CLAMP(S.iShape, 0, 1);
    CLAMP(S.iWide, 0, 5);
    BOOLIFY(S.bSmooth);
    BOOLIFY(S.bVignette);
    CLAMP(S.iRes43, 0, RES43_COUNT - 1);
    CLAMP(S.iRoyaleFit, 0, 1);
    CLAMP(S.iVolMaster, 0, 100);
    CLAMP(S.iVolMusic, 0, 100);
    CLAMP(S.iVolSfx, 0, 100);
    CLAMP(S.iMaxCredits, 1, 99);
    CLAMP(S.iCoinsPerCredit, 1, 9);
    CLAMP(S.iAttractTitleSeconds, 5, 120);
    CLAMP(S.iDemoFightLength, 0, 10);
    CLAMP(S.iDemoFightRounds, 1, 3);
    BOOLIFY(S.bContinueKeepsScore); BOOLIFY(S.bShowHiScores);
    BOOLIFY(S.bMkImpact); BOOLIFY(S.bMkRun); BOOLIFY(S.bMkUppercut); BOOLIFY(S.bMkFinish);
    BOOLIFY(S.bMkTaunt); BOOLIFY(S.bMkTeleport); BOOLIFY(S.bCpuNoDodge); BOOLIFY(S.bCpuBrain); BOOLIFY(S.bSuperJump); BOOLIFY(S.bSupers); BOOLIFY(S.bFatalityMode); BOOLIFY(S.bEndingMode);
    CLAMP(S.iDamagePct, 50, 300);
    CLAMP(S.iCpuPace, 0, 2);
    CLAMP(S.iCpuCombo, 0, 6);
    BOOLIFY(S.bFreePlay); BOOLIFY(S.bContinue); BOOLIFY(S.bContinueOnAnyLoss); BOOLIFY(S.bStoryDemos);
    BOOLIFY(S.bSkipModeSelect); BOOLIFY(S.bAttractSound); BOOLIFY(S.bTitleVideo);
    BOOLIFY(S.bWindowed); BOOLIFY(S.bPadSwap); BOOLIFY(S.bAllowPause); BOOLIFY(S.bShowCredits);
    BOOLIFY(S.bButtonsStart); BOOLIFY(S.bAttractDemoFights); BOOLIFY(S.bMechInput); BOOLIFY(S.bMechScaling);
    BOOLIFY(S.bMechInfinite); BOOLIFY(S.bMechOverhead); BOOLIFY(S.bMechChipKO); BOOLIFY(S.bMechThrowProt);
    BOOLIFY(S.bCpuLearn); BOOLIFY(S.bCpuAdapt); BOOLIFY(S.bTowers); BOOLIFY(S.bMechBlockBreak); BOOLIFY(S.bMechCornerOut);
    BOOLIFY(S.bMechThrowEscape); BOOLIFY(S.bStageFat); BOOLIFY(S.bKodes); BOOLIFY(S.bComboPct); BOOLIFY(S.bMkMsgs);
    BOOLIFY(S.bMkVoice); BOOLIFY(S.bSndPan); BOOLIFY(S.bFatDemo);
    CLAMP(S.iJuggleDmg, 0, 3);
    CLAMP(S.iFinishSecs, 3, 10);
    CLAMP(S.iFatalityInput, 0, 1);
    CLAMP(S.iShakeStyle, 0, 1);
    if (S.iDifficulty < 1) S.iDifficulty = 1;
    if (S.iDifficulty > 8) S.iDifficulty = 8;
    if (S.iRoundTime < 0 || S.iRoundTime >= ROUND_TIMES) S.iRoundTime = 0;
    if (GetPrivateProfileStringA("Arcade", "CoinSound", "", szBuf, sizeof(szBuf), szIni) == 0) {
        strcpy(szBuf, "coin.wav");
        WritePrivateProfileStringA("Arcade", "CoinSound", szBuf, szIni);
    }
    sprintf(S.szCoinSound, "%s\\%s", gszCurrentDirectory, szBuf);
    if (S.iCoinsPerCredit < 1)
        S.iCoinsPerCredit = 1;
    if (S.iMaxCredits < 1)
        S.iMaxCredits = 1;
    if (S.iContinueSeconds < 1)
        S.iContinueSeconds = 1;
    if (S.iContinueSeconds > 99)
        S.iContinueSeconds = 99;
}

static void vApplySettings(void);
static void vLoadBookkeeping(void);

static void vEnsureInit(void)
{
    if (!gbInit) {
        gbInit = 1;
        snprintf(gszCrashDir, MAX_PATH, "%s", gszCurrentDirectory);
        vCrashInstall();
        vLoadSettings();
        vLoadBookkeeping();
        srand(GetTickCount());
        vApplySettings();
    }
}

int iArcadeWindowed(void)
{
    vEnsureInit();
    return S.bWindowed;
}

int iArcadeSkipStoryDemos(void)
{
    vEnsureInit();
    return 1;                   /* (the story intros / endings were removed from the arcade build) */
}

/* CPU strength by the operator's difficulty (the story ladder's own levels are 1 or 100) */
/* which fight of the ladder this is (0 = the first), from the story script up to the current step */
static int iLadderFightNumber(void)
{
    int i, n = 0, iStep = giCurrentStoryStep[giStoryModeSide & 1];
    /* back to the start of this ladder (the jump / end before it): the script holds an easy and a
       hard ladder one after the other */
    if (iStep > 99) iStep = 99;
    for (i = iStep - 1; i >= 0; i--) {
        kgtStoryEntry *e = &gkgtLoadedCharacter[0].kgtStoryEntries[i];
        int t = e->cStoryType & 0xf;
        if (t == 3 || t == 4 || t == 0)
            break;
        if (t == 1 && e->cStageIdx)
            n++;
    }
    return n;
}

int iArcadeCpuLevel(int iLevel)
{
    static const int aiPct[8] = { 10, 25, 40, 55, 70, 85, 95, 100 };
    vEnsureInit();
    if (!S.bEnabled)
        return iLevel;
    if (iLevel == 1)
        iLevel = 100;           /* the easy ladder's level-1 CPUs follow the difficulty too */
    if (S.bLadderRamp && gkgtGameState.kgtGameMode == GAME_MODE_STORY) {
        /* MK style: the first fights are easy, each fight up the ladder is harder; the operator's
           difficulty is the middle of the ramp */
        static const int aiRamp[] = { -3, -2, -1, 0, 0, 1, 1, 2, 2, 3, 3, 3 };
        int n = iLadderFightNumber(), d;
        if (n > (int)(sizeof(aiRamp) / sizeof(aiRamp[0])) - 1)
            n = sizeof(aiRamp) / sizeof(aiRamp[0]) - 1;
        d = S.iDifficulty + aiRamp[n];
        if (S.bCpuAdapt)
            d += giAdapt;               /* UMK3's diff_adjust: up when the player wins rounds, down when he loses */
        if (d < 1) d = 1;
        if (d > 8) d = 8;
        return iLevel * aiPct[d - 1] / 100;
    }
    if (S.bCpuAdapt && gkgtGameState.kgtGameMode == GAME_MODE_STORY) {
        int d = S.iDifficulty + giAdapt;
        if (d < 1) d = 1;
        if (d > 8) d = 8;
        return iLevel * aiPct[d - 1] / 100;
    }
    return iLevel * aiPct[S.iDifficulty - 1] / 100;
}

int iArcadeRoundTime(int iSeconds)
{
    vEnsureInit();
    if (!S.bEnabled || S.iRoundTime == 0 || iSeconds <= 0)
        return iSeconds;
    return gaiRoundTimes[S.iRoundTime];
}

int iArcadeRoundsToWin(int iRounds)
{
    vEnsureInit();
    if (gbDemoFight)
        return S.iDemoFightRounds;
    if (S.bEnabled && gkgtGameState.kgtGameMode == GAME_MODE_VS_SINGLE)
        return S.iVsRounds;
    if (!S.bEnabled || S.iRounds == 0 || iRounds < 2)
        return iRounds;         /* (1-round entries are special fights: keep them) */
    return S.iRounds;
}

/* Terrordrome's difficulty picker: a pseudo fight against "ModeSelect"; skipped, the following
   life-gauge divergence then takes the full ladder (life 1 < its thresholds) */
int iArcadeSkipModeSelect(kgtStoryEntry *pEntry)
{
    int i;
    vEnsureInit();
    if (!S.bEnabled || !S.bSkipModeSelect)
        return 0;
    for (i = 0; i < 7; i++) {
        int c = (BYTE)pEntry->kgtStoryEntryCPUs[i].cCharacterIdx;
        if (c > 0 && c <= 50 && strstr(gkgtKgtSystem.szCharacterNames[c - 1], "ModeSelect")) {
            gkgtLoadedCharacter[0].iHealth = 1;
            return 1;
        }
    }
    return 0;
}

int iArcadeSkipBootLogos(void)
{
    vEnsureInit();
    return S.bEnabled && S.bSkipBootLogos;
}

/* widescreen: the frame buffer width of picture shape i ([Arcade] WideScreen: 0 = 4:3, 1 = 3:2,
   2 = 16:10, 3 = 16:9, 4 = 21:9, 5 = the shape of the monitor, at most 21:9) */
static int iWideWidthFor(int i)
{
    static const int aW[] = { 640, 720, 768, 854, 1120 };
    if (i == 5) {
        int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
        int w = sh > 0 ? (480 * sw / sh + 1) & ~1 : 640;
        return w < 640 ? 640 : (w > 1120 ? 1120 : w);
    }
    return aW[i < 0 || i > 4 ? 0 : i];
}

/* the width at start: read before the settings are loaded (the frame buffer is made first).
   (test: TD_WIDE=width) */
int iArcadeWideWidth(void)
{
    char szIni[300];
    if (getenv("TD_TEST") && getenv("TD_WIDE"))
        return atoi(getenv("TD_WIDE"));
    vIniPath(szIni);
    return iWideWidthFor(iIniInt(szIni, "WideScreen", 0));
}

int iArcadeSkipOpening(void)
{
    vEnsureInit();
    return 1;                   /* (the opening movie was removed from the arcade build) */
}

/* a demo file of the system's list (1-based) is there: the arcade build ships without the unused ones */
int iArcadeDemoThere(int iDemo)
{
    char szFile[400];
    if (iDemo < 1 || iDemo > 100 || !gkgtKgtSystem.szDemoNames[iDemo - 1][0])
        return 0;
    sprintf(szFile, "%s\\%s%s.demo", gszCurrentDirectory, gszSubScreens, gkgtKgtSystem.szDemoNames[iDemo - 1]);
    return GetFileAttributesA(szFile) != INVALID_FILE_ATTRIBUTES;
}

/* ---- applying and saving the settings ---------------------------------------------------------- */
static int giMechSaved[12];     /* the [Mech] tuning values, used while a group is switched on */
static int gbMechSaved;
static int giAppliedMaster = -1, giAppliedMusic = -1, giAppliedSfx = -1;

static void vApplySound(int bMute)
{
    int m = bMute ? 0 : S.iVolMaster;
    int iMus = gbKodeSilent ? 0 : S.iVolMusic;     /* (Kombat Kode: SILENT KOMBAT) */
    if (m != giAppliedMaster || iMus != giAppliedMusic || S.iVolSfx != giAppliedSfx) {
        giAppliedMaster = m;
        giAppliedMusic = iMus;
        giAppliedSfx = S.iVolSfx;
        vSndSetVolumes(m, iMus, S.iVolSfx);
    }
}

static void vApplySettings(void)
{
    static const int aiMix[8] = { 30, 45, 60, 75, 85, 95, 100, 100 };
    vPlatSetDisplay(S.iCrtMode, S.iScan, S.iMask, S.iGlow, S.iBright, S.iCurve, S.iTilt, 0, 0, S.iScreenSize, S.iRoyaleFit);
    if (!(getenv("TD_TEST") && getenv("TD_WIDE")))
        vPlatWideRequest(iWideWidthFor(S.iWide));       /* (taken over at the start of the next frame) */
    vPlatSetPadSwap(S.bPadSwap);
    giAppliedMaster = -1;
    vApplySound(0);
    /* fight mechanics: the groups switch the tuned [Mech] values on or off */
    vMechEnsureInit();
    if (!gbMechSaved) {
        gbMechSaved = 1;
        giMechSaved[0] = giMechInputLeniency ? giMechInputLeniency : 5;
        giMechSaved[1] = giMechButtonSync ? giMechButtonSync : 3;
        giMechSaved[2] = giMechComboScaleStart ? giMechComboScaleStart : 2;
        giMechSaved[3] = giMechComboScaleStep ? giMechComboScaleStep : 10;
        giMechSaved[4] = giMechJuggleLimit ? giMechJuggleLimit : 8;
        giMechSaved[5] = giMechComboMaxHits ? giMechComboMaxHits : 30;
        giMechSaved[6] = giMechHitstunDecayRate ? giMechHitstunDecayRate : 50;
        giMechSaved[7] = giMechAirOverhead ? giMechAirOverhead : 24;
        giMechSaved[8] = giMechThrowProtect ? giMechThrowProtect : 10;
    }
    giMechInputLeniency = S.bMechInput ? giMechSaved[0] : 0;
    giMechButtonSync = S.bMechInput ? giMechSaved[1] : 0;
    giMechBufferHitstop = S.bMechInput;
    giMechNoRepeatFire = S.bMechInput;
    giMechComboScaleStart = S.bMechScaling ? giMechSaved[2] : 0;
    giMechComboScaleStep = S.bMechScaling ? giMechSaved[3] : 0;
    giMechJuggleLimit = S.bMechInfinite ? giMechSaved[4] : 0;
    giMechComboMaxHits = S.bMechInfinite ? giMechSaved[5] : 0;
    giMechHitstunDecayRate = S.bMechInfinite ? giMechSaved[6] : 0;
    giMechAirOverhead = S.bMechOverhead ? giMechSaved[7] : 0;
    giMechChipNoKO = !S.bMechChipKO;
    giMechThrowProtect = S.bMechThrowProt ? giMechSaved[8] : 0;
    giMechCpuReadMixups = aiMix[S.iDifficulty - 1];
    giMechBlockBreak = S.bMechBlockBreak;
    giMechJugglePct = gaiJugglePct[S.iJuggleDmg];
    giMechCornerOut = S.bMechCornerOut;
    giMechThrowEscape = S.bMechThrowEscape;
}

static void vIniSet(const char *szIni, const char *szSec, const char *szKey, int v)
{
    char szBuf[32];
    sprintf(szBuf, "%d", v);
    WritePrivateProfileStringA(szSec, szKey, szBuf, szIni);
}

static void vSaveSettings(void)
{
    static const char *aszB[8] = { "A", "B", "C", "D", "E", "F", "Start", "Coin" };
    char szIni[300];
    int pl, k;
    vIniPath(szIni);
    vIniSet(szIni, "Arcade", "FreePlay", S.bFreePlay);
    vIniSet(szIni, "Arcade", "CoinsPerCredit", S.iCoinsPerCredit);
    vIniSet(szIni, "Arcade", "MaxCredits", S.iMaxCredits);
    vIniSet(szIni, "Arcade", "ContinueSeconds", S.iContinueSeconds);
    vIniSet(szIni, "Arcade", "Continue", S.bContinue);
    vIniSet(szIni, "Arcade", "AttractTitleSeconds", S.iAttractTitleSeconds);
    vIniSet(szIni, "Arcade", "AttractDemoFights", S.bAttractDemoFights);
    vIniSet(szIni, "Arcade", "DemoFightTime", S.iDemoFightLength);
    vIniSet(szIni, "Arcade", "DemoRoundsToWin", S.iDemoFightRounds);
    vIniSet(szIni, "Arcade", "ContinueKeepsScore", S.bContinueKeepsScore);
    vIniSet(szIni, "Arcade", "ShowHighScores", S.bShowHiScores);
    vIniSet(szIni, "Arcade", "MkImpact", S.bMkImpact);
    vIniSet(szIni, "Arcade", "DamagePercent", S.iDamagePct);
    vIniSet(szIni, "Arcade", "CpuPace", S.iCpuPace);
    vIniSet(szIni, "Arcade", "CpuComboHits", S.iCpuCombo);
    vIniSet(szIni, "Arcade", "MkRun", S.bMkRun);
    vIniSet(szIni, "Arcade", "MkUppercut", S.bMkUppercut);
    vIniSet(szIni, "Arcade", "MkFinish", S.bMkFinish);
    vIniSet(szIni, "Arcade", "MkTauntCancel", S.bMkTaunt);
    vIniSet(szIni, "Arcade", "MkFreddyTeleport", S.bMkTeleport);
    vIniSet(szIni, "Arcade", "CpuNoDodge", S.bCpuNoDodge);
    vIniSet(szIni, "Arcade", "CpuSmartAI", S.bCpuBrain);
    vIniSet(szIni, "Arcade", "Blood", S.iBlood);
    vIniSet(szIni, "Arcade", "SuperJump", S.bSuperJump);
    vIniSet(szIni, "Arcade", "MvcSupers", S.bSupers);
    vIniSet(szIni, "Arcade", "FatalityMode", S.bFatalityMode);
    vIniSet(szIni, "Arcade", "EndingMode", S.bEndingMode);
    vIniSet(szIni, "Arcade", "CoinKey1", S.iCoinKey[0]);
    vIniSet(szIni, "Arcade", "CoinKey2", S.iCoinKey[1]);
    vIniSet(szIni, "Arcade", "StartKey1", S.iStartKey[0]);
    vIniSet(szIni, "Arcade", "StartKey2", S.iStartKey[1]);
    vIniSet(szIni, "Arcade", "AllowPause", S.bAllowPause);
    vIniSet(szIni, "Arcade", "ShowCredits", S.bShowCredits);
    vIniSet(szIni, "Arcade", "ButtonsStart", S.bButtonsStart);
    vIniSet(szIni, "Arcade", "Difficulty", S.iDifficulty);
    vIniSet(szIni, "Arcade", "RoundsToWin", S.iRounds);
    vIniSet(szIni, "Arcade", "VersusRoundsToWin", S.iVsRounds);
    vIniSet(szIni, "Arcade", "LadderDifficultyRamp", S.bLadderRamp);
    vIniSet(szIni, "Arcade", "SelectSeconds", S.iSelectSeconds);
    vIniSet(szIni, "Arcade", "RoundTime", S.iRoundTime);
    vIniSet(szIni, "Arcade", "StoryIntrosEndings", S.bStoryDemos);
    vIniSet(szIni, "Arcade", "SkipDifficultySelect", S.bSkipModeSelect);
    vIniSet(szIni, "Arcade", "VolumeMaster", S.iVolMaster);
    vIniSet(szIni, "Arcade", "VolumeMusic", S.iVolMusic);
    vIniSet(szIni, "Arcade", "VolumeEffects", S.iVolSfx);
    vIniSet(szIni, "Arcade", "AttractSound", S.bAttractSound);
    vIniSet(szIni, "Arcade", "TitleVideo", S.bTitleVideo);
    vIniSet(szIni, "Arcade", "CrtMode", S.iCrtMode);
    vIniSet(szIni, "Arcade", "CrtScanlines", S.iScan);
    vIniSet(szIni, "Arcade", "CrtMask", S.iMask);
    vIniSet(szIni, "Arcade", "CrtGlow", S.iGlow);
    vIniSet(szIni, "Arcade", "CrtBrightness", S.iBright);
    vIniSet(szIni, "Arcade", "CrtCurvature", S.iCurve);
    vIniSet(szIni, "Arcade", "CrtTilt", S.iTilt);
    vIniSet(szIni, "Arcade", "PictureSize", S.iScreenSize);
    vIniSet(szIni, "Arcade", "ScreenShape", S.iShape);
    vIniSet(szIni, "Arcade", "WideScreen", S.iWide);
    vIniSet(szIni, "Arcade", "MotionSmoothing", S.bSmooth);
    vIniSet(szIni, "Arcade", "StageVignette", S.bVignette);
    vIniSet(szIni, "Arcade", "Res43", S.iRes43);
    vIniSet(szIni, "Arcade", "RoyaleSize", S.iRoyaleFit);
    vIniSet(szIni, "Arcade", "Windowed", S.bWindowed);
    vIniSet(szIni, "Arcade", "PadSwap", S.bPadSwap);
    vIniSet(szIni, "Arcade", "MechInputAssist", S.bMechInput);
    vIniSet(szIni, "Arcade", "MechComboScaling", S.bMechScaling);
    vIniSet(szIni, "Arcade", "MechInfiniteProtection", S.bMechInfinite);
    vIniSet(szIni, "Arcade", "MechJumpInsOverhead", S.bMechOverhead);
    vIniSet(szIni, "Arcade", "MechChipKO", S.bMechChipKO);
    vIniSet(szIni, "Arcade", "MechThrowProtection", S.bMechThrowProt);
    vIniSet(szIni, "Arcade", "CpuLearns", S.bCpuLearn);
    vIniSet(szIni, "Arcade", "CpuAdapts", S.bCpuAdapt);
    vIniSet(szIni, "Arcade", "ChooseYourDestiny", S.bTowers);
    vIniSet(szIni, "Arcade", "MechBlockBreak", S.bMechBlockBreak);
    vIniSet(szIni, "Arcade", "JuggleDamage", S.iJuggleDmg);
    vIniSet(szIni, "Arcade", "MechCornerPushOut", S.bMechCornerOut);
    vIniSet(szIni, "Arcade", "MechThrowEscape", S.bMechThrowEscape);
    vIniSet(szIni, "Arcade", "FinishSeconds", S.iFinishSecs);
    vIniSet(szIni, "Arcade", "FatalityInput", S.iFatalityInput);
    vIniSet(szIni, "Arcade", "StageFatalities", S.bStageFat);
    vIniSet(szIni, "Arcade", "ShakeStyle", S.iShakeStyle);
    vIniSet(szIni, "Arcade", "KombatKodes", S.bKodes);
    vIniSet(szIni, "Arcade", "ComboDamage", S.bComboPct);
    vIniSet(szIni, "Arcade", "MkMessages", S.bMkMsgs);
    vIniSet(szIni, "Arcade", "MkAnnouncer", S.bMkVoice);
    vIniSet(szIni, "Arcade", "StereoPanning", S.bSndPan);
    vIniSet(szIni, "Arcade", "FatalityDemos", S.bFatDemo);
    for (pl = 0; pl < 2; pl++)
        for (k = 0; k < 8; k++) {
            char szKey[32];
            sprintf(szKey, "Pad%d%s", pl + 1, aszB[k]);
            vIniSet(szIni, "Arcade", szKey, giPadMap[pl][k]);
        }
    vSaveGameConfig();          /* the keyboard layouts ("PlayerN KEY ...") */
}

static void vLoadBookkeeping(void)
{
    char szIni[300];
    vIniPath(szIni);
    giBkCoins = GetPrivateProfileIntA("Bookkeeping", "Coins", 0, szIni);
    giBkGames = GetPrivateProfileIntA("Bookkeeping", "GamesStarted", 0, szIni);
    giBkContinues = GetPrivateProfileIntA("Bookkeeping", "Continues", 0, szIni);
    giBkChallenges = GetPrivateProfileIntA("Bookkeeping", "Challengers", 0, szIni);
    giBkMinutes = GetPrivateProfileIntA("Bookkeeping", "PlayMinutes", 0, szIni);
    {   /* (UMK3's "KANO CHOSEN ..." audits) how often each fighter was picked, by system list index */
        int i;
        char szKey[16];
        for (i = 0; i < 50; i++) {
            sprintf(szKey, "Picked%02d", i + 1);
            giBkPicks[i] = GetPrivateProfileIntA("Bookkeeping", szKey, 0, szIni);
        }
    }
}

static void vSaveBookkeeping(void)
{
    char szIni[300];
    vIniPath(szIni);
    vIniSet(szIni, "Bookkeeping", "Coins", giBkCoins);
    vIniSet(szIni, "Bookkeeping", "GamesStarted", giBkGames);
    vIniSet(szIni, "Bookkeeping", "Continues", giBkContinues);
    vIniSet(szIni, "Bookkeeping", "Challengers", giBkChallenges);
    vIniSet(szIni, "Bookkeeping", "PlayMinutes", giBkMinutes);
    {
        int i;
        char szKey[16];
        for (i = 0; i < 50; i++) {
            sprintf(szKey, "Picked%02d", i + 1);
            if (giBkPicks[i] || GetPrivateProfileIntA("Bookkeeping", szKey, 0, szIni))
                vIniSet(szIni, "Bookkeeping", szKey, giBkPicks[i]);
        }
    }
}

/* main.c, at exit */
void vArcadeShutdown(void)
{
    if (gbInit)
        vSaveBookkeeping();
}

static kgtEngineObject *pFindObject(int iJumpIdx)
{
    int i;
    for (i = 0; i < 1024; i++)
        if (gkgtEngineObjects[i].iJumpIdx == iJumpIdx)
            return &gkgtEngineObjects[i];
    return NULL;
}

static int bHasCredit(void)
{
    return S.bFreePlay || giCredits > 0;
}

static void vUseCredit(void)
{
    if (!S.bFreePlay && giCredits > 0)
        giCredits--;
}

static int bKeyDown(int vk)
{
    return vk > 0 && vk < 256 && (gcKeyState[vk] & 0x80);
}

/* Run engine code "as" object pObj (the engine's flow functions assume they are called from inside
   the current object's handler: vResetObjectsAndSpeed spares it, new objects get it as parent). */
static kgtEngineObject *gpSavedCurrent;
static void vEnter(kgtEngineObject *pObj) { gpSavedCurrent = gpkgtCurrentEngineObject; gpkgtCurrentEngineObject = pObj; }
static void vLeave(void) { gpkgtCurrentEngineObject = gpSavedCurrent; }

/* back to the attract mode: the title (iStep 2) or the opening demo (iStep 0) */
static void vGoToAttract(kgtEngineObject *pFrom, int iStep)
{
    kgtEngineObject *pMenu;
    vEnter(pFrom);
    vResetObjectsAndSpeed();
    gkgtGameState.bPaused = 0;
    gkgtGameState.iCurrentRound = 0;
    gkgtGameState.iGameStateNumber = 1000;
    pMenu = kgtoNewEngineObject(MENU_TRAVERSAL, 0x7f, 0, 0);
    pMenu->iProcessStep = iStep;
    if (pFrom)
        pFrom->iJumpIdx = RESET_IDX;
    vLeave();
    giIdleTicks = 0;
}

/* ---- F12: screenshot of the frame buffer as a 24-bit BMP next to the exe (shot_NNN.bmp) ---- */
static void vSaveScreenshotAs(const char *szName);
static void vSaveScreenshot(void)
{
    char szName[64];
    char szFile[300];
    int n;
    for (n = 1; n < 1000; n++) {
        sprintf(szName, "shot_%03d.bmp", n);
        sprintf(szFile, "%s\\%s", gszCurrentDirectory, szName);
        if (GetFileAttributesA(szFile) == INVALID_FILE_ATTRIBUTES)
            break;
    }
    vSaveScreenshotAs(szName);
}

static void vSaveScreenshotAs(const char *szName)
{
    char szFile[300];
    int x, y;
    FILE *f;
    BYTE hdr[54] = {0}, row[1280 * 3];
    WORD *p;
    sprintf(szFile, "%s\\%s", gszCurrentDirectory, szName);
    if (!gpFrameBits || !(f = fopen(szFile, "wb")))
        return;
    hdr[0] = 'B'; hdr[1] = 'M';
    *(DWORD *)&hdr[2] = 54 + ((giFbW * 3 + 3) & ~3) * 480;
    *(DWORD *)&hdr[10] = 54;
    *(DWORD *)&hdr[14] = 40;
    *(LONG *)&hdr[18] = giFbW;
    *(LONG *)&hdr[22] = 480;
    *(WORD *)&hdr[26] = 1;
    *(WORD *)&hdr[28] = 24;
    fwrite(hdr, 1, 54, f);
    for (y = 479; y >= 0; y--) {
        p = (WORD *)gpFrameBits + y * giFbW;
        for (x = 0; x < giFbW; x++) {
            WORD c = p[x];
            int r, g, b;
            if (giScreenMode) { r = c >> 11; g = (c >> 6) & 31; b = c & 31; }
            else { r = (c >> 10) & 31; g = (c >> 5) & 31; b = c & 31; }
            row[x * 3] = (BYTE)(b << 3); row[x * 3 + 1] = (BYTE)(g << 3); row[x * 3 + 2] = (BYTE)(r << 3);
        }
        fwrite(row, 1, (giFbW * 3 + 3) & ~3, f);
    }
    fclose(f);
}

/* F9: dump the loaded demo's images (8-bit BMPs, palette 0 or their own) and its image steps into
   dump_demo\ - to find / edit the artwork of a demo screen */
static void vDumpDemo(void)
{
    char szDir[300], szFile[400];
    kgt_core *pCore = &gkgtLoadedDemo.kgtCore;
    FILE *f;
    int i, x, y;
    BYTE *pBuf;

    sprintf(szDir, "%s\\dump_demo", gszCurrentDirectory);
    CreateDirectoryA(szDir, NULL);
    sprintf(szFile, "%s\\steps.txt", szDir);
    if ((f = fopen(szFile, "w")) != NULL) {
        fprintf(f, "demo '%s' images %d skills %d\n", pCore->szName, pCore->iImagesCount, pCore->iActionsCount);
        for (i = 1; i < pCore->iActionsCount - 1; i++) {
            int s0 = (unsigned short)pCore->pSkillsAlloc[i].shStartingStepIdx;
            int s1 = (unsigned short)pCore->pSkillsAlloc[i + 1].shStartingStepIdx;
            fprintf(f, "skill %d '%s' group %d steps %d-%d\n", i, pCore->pSkillsAlloc[i].szName,
                    pCore->pSkillsAlloc[i].iDefaultScriptGroup, s0, s1 - 1);
            for (x = s0; x < s1; x++) {
                BYTE *b = (BYTE *)&pCore->pSkillScriptsAlloc[x];
                if (b[0] == 12)
                    fprintf(f, "   step %d IMAGE %d wait %d x %d y %d\n", x, (*(WORD *)(b + 3)) & 0x3fff,
                            *(WORD *)(b + 1), *(short *)(b + 5), *(short *)(b + 7));
                else
                    fprintf(f, "   step %d cmd 0x%02x\n", x, b[0]);
            }
        }
        fclose(f);
    }
    pBuf = (BYTE *)malloc(4096 * 4096 + 0x400);
    if (!pBuf)
        return;
    for (i = 0; i < pCore->iImagesCount && i < 600; i++) {
        kgtImageHeader *h = &pCore->pImageHeaders[i];
        BYTE *pPix, *pPal;
        BYTE hdr[54] = {0}, pal[1024];
        int stride, w = h->iWidth, ht = h->iHeight;
        if (!h->pAlloc || w <= 0 || ht <= 0 || w > 4096 || ht > 4096)
            continue;
        if (h->iSize) {
            iKgtDecompress(pBuf, (BYTE *)h->pAlloc, h->iSize);
            pPix = pBuf;
        } else {
            pPix = (BYTE *)h->pAlloc;
        }
        if (h->iFlags & 1) {
            pPal = pPix;
            pPix += 0x400;
            memcpy(pal, pPal, 1024);
        } else {
            for (x = 0; x < 256; x++) {
                kgtPallette *c = &pCore->kgtPalettes[x];
                pal[x * 4] = c->cBlue; pal[x * 4 + 1] = c->cGreen; pal[x * 4 + 2] = c->cRed; pal[x * 4 + 3] = 0;
            }
        }
        stride = (w + 3) & ~3;
        sprintf(szFile, "%s\\img_%03d.bmp", szDir, i);
        if (!(f = fopen(szFile, "wb")))
            continue;
        hdr[0] = 'B'; hdr[1] = 'M';
        *(DWORD *)&hdr[2] = 54 + 1024 + stride * ht;
        *(DWORD *)&hdr[10] = 54 + 1024;
        *(DWORD *)&hdr[14] = 40;
        *(LONG *)&hdr[18] = w;
        *(LONG *)&hdr[22] = ht;
        *(WORD *)&hdr[26] = 1;
        *(WORD *)&hdr[28] = 8;
        *(DWORD *)&hdr[46] = 256;
        fwrite(hdr, 1, 54, f);
        fwrite(pal, 1, 1024, f);
        for (y = ht - 1; y >= 0; y--) {
            BYTE row[4096] = {0};
            memcpy(row, pPix + y * w, w);
            fwrite(row, 1, stride, f);
        }
        fclose(f);
    }
    free(pBuf);
}

/* ---- art overrides --------------------------------------------------------------------------------
   arcade_art\<kind>\<file name>\img_NNN.bmp replaces image NNN of that file when it is loaded
   (kind: demo / stage).  The BMP must be 8-bit (256 colours); its palette becomes the image's own
   palette.  Palette index 0 is transparent, as in the original images. */
static int iLoadBmp8(const char *szFile, int *pW, int *pH, BYTE **ppData)
{
    FILE *f;
    BYTE hdr[54];
    int w, h, bpp, stride, y, nPal, bTopDown = 0;
    DWORD dwOff;
    BYTE *pData, pal[1024] = {0};

    if (!(f = fopen(szFile, "rb")))
        return 0;
    if (fread(hdr, 1, 54, f) != 54 || hdr[0] != 'B' || hdr[1] != 'M') {
        fclose(f);
        return 0;
    }
    dwOff = *(DWORD *)&hdr[10];
    w = *(LONG *)&hdr[18];
    h = *(LONG *)&hdr[22];
    bpp = *(WORD *)&hdr[28];
    nPal = *(DWORD *)&hdr[46];
    if (h < 0) {
        h = -h;
        bTopDown = 1;
    }
    if (bpp != 8 || *(DWORD *)&hdr[30] != 0 || w <= 0 || h <= 0 || w > 4096 || h > 4096) {
        fclose(f);
        return 0;
    }
    if (nPal <= 0 || nPal > 256)
        nPal = 256;
    fseek(f, 14 + *(DWORD *)&hdr[14], SEEK_SET);
    fread(pal, 4, nPal, f);
    pData = (BYTE *)GlobalAlloc(GMEM_FIXED, 0x400 + w * h);
    if (!pData) {
        fclose(f);
        return 0;
    }
    memcpy(pData, pal, 0x400);
    stride = (w + 3) & ~3;
    for (y = 0; y < h; y++) {
        int iRow = bTopDown ? y : h - 1 - y;
        fseek(f, dwOff + y * stride, SEEK_SET);
        fread(pData + 0x400 + iRow * w, 1, w, f);
    }
    fclose(f);
    *pW = w;
    *pH = h;
    *ppData = pData;
    return 1;
}

void vArcadeOverrideImages(kgt_core *pCore, const char *szKind, const char *szName)
{
    char szDir[400], szFile[460];
    int i, w, h, n = 0;
    BYTE *pData;
    if (!szName || !szName[0])
        return;
    sprintf(szDir, "%s\\arcade_art\\%s\\%s", gszCurrentDirectory, szKind, szName);
    if (GetFileAttributesA(szDir) != INVALID_FILE_ATTRIBUTES) {
        for (i = 0; i < pCore->iImagesCount && i < 8192; i++) {
            sprintf(szFile, "%s\\img_%03d.bmp", szDir, i);
            if (GetFileAttributesA(szFile) == INVALID_FILE_ATTRIBUTES)
                continue;
            if (!iLoadBmp8(szFile, &w, &h, &pData))
                continue;
            if (pCore->pImageHeaders[i].pAlloc)
                GlobalFree(pCore->pImageHeaders[i].pAlloc);
            pCore->pImageHeaders[i].pAlloc = (int *)pData;
            pCore->pImageHeaders[i].iWidth = w;
            pCore->pImageHeaders[i].iHeight = h;
            pCore->pImageHeaders[i].iFlags |= 1;       /* own palette in front of the pixels */
            pCore->pImageHeaders[i].iSize = 0;         /* not compressed */
            n++;
        }
    }
    /* ARCADE clean-room title background: when no custom Game mode BMPs exist, crop & zoom the
       right side of Game mode.demo's 640x480 curtain animation (x=264..639, y=60..341, exact 4:3)
       directly from the user's own Terrordrome file so the old PC menu text is framed out and only
       the billowing window curtain shows behind the TERRORDROME logo */
    if (n == 0 && _stricmp(szKind, "demo") == 0 && _stricmp(szName, "Game mode") == 0) {
        static BYTE abZoom[640 * 480];
        const int x0 = 272, y0 = 64, cw = 368, ch = 276;
        for (i = 0; i < pCore->iImagesCount && i < 34; i++) {
            kgtImageHeader *im = &pCore->pImageHeaders[i];
            BYTE *pix;
            int y, x;
            if (!im->pAlloc || im->iWidth != 640 || im->iHeight != 480 || im->iSize != 0 || !(im->iFlags & 1))
                continue;
            pix = (BYTE *)im->pAlloc + 0x400;
            for (y = 0; y < 480; y++) {
                const BYTE *srcRow = pix + (y0 + (y * ch) / 480) * 640 + x0;
                BYTE *dstRow = abZoom + y * 640;
                for (x = 0; x < 640; x++)
                    dstRow[x] = srcRow[(x * cw) / 640];
            }
            memcpy(pix, abZoom, 640 * 480);
        }
    }
    /* ARCADE clean-room select transition: in Char select story / VS.demo, Script 5's first two
       frames (img #9 and #10) still show the old PC "Story mode / Versus mode / Training" wall
       before the camera pans past it into img #11..#16.  Skip #9 and #10 straight to #11 so the
       transition flies cleanly out the window from our zoomed curtain title screen. */
    if (n == 0 && _stricmp(szKind, "demo") == 0
        && (_stricmp(szName, "Char select story") == 0 || _stricmp(szName, "Char select VS") == 0)
        && pCore->pSkillsAlloc && pCore->pSkillScriptsAlloc) {
        int s;
        for (s = 0; s < pCore->iActionsCount; s++) {
            int st0 = (WORD)pCore->pSkillsAlloc[s].shStartingStepIdx;
            int st1 = (s + 1 < pCore->iActionsCount) ? (WORD)pCore->pSkillsAlloc[s + 1].shStartingStepIdx : st0;
            int k;
            if (_stricmp(pCore->pSkillsAlloc[s].szName, "Script    5") != 0)
                continue;
            for (k = st0; k < st1; k++) {
                BYTE *st = (BYTE *)&pCore->pSkillScriptsAlloc[k];
                if (st[0] == 0x0c) {
                    WORD wImg = *(WORD *)(st + 3);
                    int idx = wImg & 0x3fff;
                    if (idx == 9 || idx == 10) {
                        *(WORD *)(st + 1) = 1;                  /* 1 frame instead of 20 / 8 */
                        *(WORD *)(st + 3) = (WORD)((wImg & ~0x3fff) | 11);
                    }
                }
            }
        }
    }
}

/* ---- new animations: arcade_art\anims\<fighter file>\<skill name>\001.bmp, 002.bmp ... (8-bit BMPs,
   own palette, index 0 transparent; each frame stands bottom-centre on the fighter's position, as the
   game's own images do).  The frames are added to the fighter's images and the skill's image steps
   are pointed at them, spread over its steps in order (its timing and hit boxes stay the game's). */
void vArcadeCustomAnims(kgt_character_struct *pChar, const char *szName)
{
    char szDir[400], szPat[460], szFile[460];
    WIN32_FIND_DATAA fd;
    HANDLE h;
    kgt_core *pCore = &pChar->kgtCore;
    if (!S.bEnabled || !szName || !szName[0])
        return;
    sprintf(szPat, "%s\\arcade_art\\anims\\%s\\*", gszCurrentDirectory, szName);
    h = FindFirstFileA(szPat, &fd);
    if (h == INVALID_HANDLE_VALUE)
        return;
    do {
        int iSkill = -1, i, n, st, k, m, j, aiSlotOf[64];
        BYTE *apData[64];
        int aw[64], ah[64];
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == '.')
            continue;
        for (i = 0; i < pCore->iActionsCount; i++)
            if (_stricmp(pCore->pSkillsAlloc[i].szName, fd.cFileName) == 0) { iSkill = i; break; }
        if (iSkill <= 0)
            continue;
        sprintf(szDir, "%s\\arcade_art\\anims\\%s\\%s", gszCurrentDirectory, szName, fd.cFileName);
        for (n = 0; n < 64; n++) {
            sprintf(szFile, "%s\\%03d.bmp", szDir, n + 1);
            if (!iLoadBmp8(szFile, &aw[n], &ah[n], &apData[n]))
                break;
        }
        /* into empty image slots, from the top down (every fighter file has thousands) */
        {
            int aSlot[64], f = 0;
            for (i = (pCore->iImagesCount < 0x2000 ? pCore->iImagesCount : 0x2000) - 1; i > 0 && f < n; i--)
                if (!pCore->pImageHeaders[i].pAlloc && pCore->pImageHeaders[i].iWidth == 0)
                    aSlot[f++] = i;
            if (f < n) {
                for (j = 0; j < n; j++) GlobalFree(apData[j]);
                continue;
            }
            for (j = 0; j < n; j++) {
                kgtImageHeader *ph = &pCore->pImageHeaders[aSlot[j]];
                ph->pAlloc = (int *)apData[j];
                ph->iWidth = aw[j];
                ph->iHeight = ah[j];
                ph->iFlags = 1;                 /* own palette */
                ph->iSize = 0;
            }
            memcpy(aiSlotOf, aSlot, sizeof(aSlot));
        }
        /* the skill's image steps, in order, to the new frames */
        st = (WORD)pCore->pSkillsAlloc[iSkill].shStartingStepIdx;
        for (m = 0, k = 1; k < 400; k++) {
            BYTE *b = (BYTE *)&pCore->pSkillScriptsAlloc[st + k];
            if (b[0] == 0) break;
            if (b[0] == 0x0c) m++;
        }
        for (j = 0, k = 1; k < 400 && m; k++) {
            BYTE *b = (BYTE *)&pCore->pSkillScriptsAlloc[st + k];
            if (b[0] == 0) break;
            if (b[0] == 0x0c) {
                WORD *pw = (WORD *)(b + 3);
                *pw = (WORD)((*pw & 0x4000) | aiSlotOf[j * n / m]);
                *(short *)(b + 5) = 0;          /* shX: the frames carry their own offset (shY kept) */
                j++;
            }
        }
        vPlatLog("anims: %s '%s' -> %d new frames over %d image steps", szName, fd.cFileName, n, m);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}

/* arcade_info.txt: what the system file sets up (written once, for the arcade setup) */
static void vWriteInfo(void)
{
    char szFile[300];
    FILE *f;
    int i;
    sprintf(szFile, "%s\\arcade_info.txt", gszCurrentDirectory);
    if (!(f = fopen(szFile, "w")))
        return;
    fprintf(f, "game: %s\n", gkgtKgtSystem.kgtCore.szName);
    fprintf(f, "cSystemBitmask=0x%02x (4 story, 8 vs, 0x10 team, 0x40 press start)\n", (BYTE)gkgtKgtSystem.cSystemBitmask);
    fprintf(f, "demos: opening=%d title=%d story=%d vs=%d team=%d gameover=%d\n",
            gkgtKgtSystem.cOpeningDemoIdx, gkgtKgtSystem.cTitleDemoIdx, gkgtKgtSystem.cStoryModeDemoIdx,
            gkgtKgtSystem.cVsSingleDemoIdx, gkgtKgtSystem.cVsTeamDemoIdx, gkgtKgtSystem.cGameOverDemoIdx);
    for (i = 0; i < 50; i++)
        if (gkgtKgtSystem.szCharacterNames[i][0])
            fprintf(f, "char %2d flags %d  %s\n", i, gkgtKgtSystem.cCharacterModeFlags[i], gkgtKgtSystem.szCharacterNames[i]);
    for (i = 0; i < 50; i++)
        if (gkgtKgtSystem.szStageNames[i][0])
            fprintf(f, "stage %2d  %s\n", i, gkgtKgtSystem.szStageNames[i]);
    for (i = 0; i < 100; i++)
        if (gkgtKgtSystem.szDemoNames[i][0])
            fprintf(f, "demo %2d  %s\n", i + 1, gkgtKgtSystem.szDemoNames[i]);
    fprintf(f, "rounds=%d stage=%d\n", giConfigNumberOfRounds, giConfigTestplayStageNb);
    fclose(f);
}

/* ---- demo fights ------------------------------------------------------------------------------ */
static int bNameOk(const char *sz)
{
    return sz[0] && !strstr(sz, "ModeSelect") && !strstr(sz, "NOT A STAGE") && !strstr(sz, "zmini");
}

/* the file exists (random picks must not hit a missing file: the engine would stop with a message) */
static int bFileThere(const char *szName, const char *szExt)
{
    char szFile[400];
    sprintf(szFile, "%s\\%s%s%s", gszCurrentDirectory,
            !_stricmp(szExt, ".player") ? gszSubFighters : (!_stricmp(szExt, ".stage") ? gszSubStages : (!_stricmp(szExt, ".demo") ? gszSubScreens : "")),
            szName, szExt);
    return GetFileAttributesA(szFile) != INVALID_FILE_ATTRIBUTES;
}

static int iChallengeOver(void);
static void vEndDemoFight(void)
{
    if (!gbDemoFight)
        return;
    gbDemoFight = 0;
    gbFatDemo = 0;
    giConfigTestplayStageNb = giSavedStage;
    giConfigNumberOfRounds = giSavedRounds;
    gkgtLoadedCharacter[0].bCpuControlled = 0;
    gkgtLoadedCharacter[1].bCpuControlled = 0;
}

static int bStartDemoFight(kgtEngineObject *pMenu)
{
    int aiChars[50], aiStages[50];
    int nChars = 0, nStages = 0, i, a, b;

    for (i = 0; i < 50; i++) {
        if (bNameOk(gkgtKgtSystem.szCharacterNames[i]) && (gkgtKgtSystem.cCharacterModeFlags[i] & 2)
            && bFileThere(gkgtKgtSystem.szCharacterNames[i], ".player"))
            aiChars[nChars++] = i;
        if (bNameOk(gkgtKgtSystem.szStageNames[i]) && bFileThere(gkgtKgtSystem.szStageNames[i], ".stage"))
            aiStages[nStages++] = i;
    }
    if (nChars < 1 || nStages < 1)
        return 0;
    a = aiChars[rand() % nChars];
    b = aiChars[rand() % nChars];
    if (nChars > 1)
        while (b == a)
            b = aiChars[rand() % nChars];

    giSavedStage = giConfigTestplayStageNb;
    giSavedRounds = giConfigNumberOfRounds;
    giConfigTestplayStageNb = aiStages[rand() % nStages];
    giConfigNumberOfRounds = S.iDemoFightRounds;

    vEnter(pMenu);
    vResetObjectsAndSpeed();
    for (i = 0; i < 8; i++) {
        gkgtGameState.iCharSelect[i] = -1;
        gkgtLoadedCharacter[i].iColor = -1;
    }
    gkgtGameState.kgtGameMode = GAME_MODE_VS_SINGLE;
    gbStoryMode = 0;
    gkgtGameState.iCharSelect[0] = a;
    gkgtGameState.iCharSelect[1] = b;
    for (i = 0; i < 2; i++) {
        gkgtLoadedCharacter[i].bCpuControlled = 1;
        gkgtLoadedCharacter[i].iCpuLevel = 60 + rand() % 41;
        gkgtLoadedCharacter[i].iCpuMode = 1;
        gkgtLoadedCharacter[i].iWins = 0;
    }
    gkgtLoadedCharacter[0].iColor = 0;
    gkgtLoadedCharacter[1].iColor = 1;
    gkgtGameState.bPaused = 0;
    gbDemoFight = 1;
    giDemoTicks = 0;
    /* every second demo fight: a FATALITY DEMONSTRATION (UMK3's attract mode) */
    gbFatDemo = S.bFatDemo && S.bMkFinish && (++giDemoCount % 2) == 0;
    kgtoNewEngineObject(BATTLE_STATE, 0x7f, 0, 0);
    pMenu->iJumpIdx = RESET_IDX;
    vLeave();
    return 1;
}

/* engine hooks for the demo fight */
int iArcadeIsDemoFight(void)
{
    return gbDemoFight;
}

/* called from vjmpHandleBattleState when a versus match is over: a demo fight returns to the title */
int iArcadeDemoFightOver(void)
{
    if (gbChallenge)
        return iChallengeOver();
    if (!gbDemoFight)
        return 0;
    gbDemoDone = 1;
    vEndDemoFight();
    vResetObjectsAndSpeed();            /* (inside the battle object's handler) */
    gkgtGameState.iGameStateNumber = 1000;
    gkgtGameState.iCurrentRound = 0;
    kgtoNewEngineObject(MENU_TRAVERSAL, 0x7f, 0, 0)->iProcessStep = 2;
    gpkgtCurrentEngineObject->iJumpIdx = RESET_IDX;
    giIdleTicks = 0;
    return 1;
}

/* called from vjmpHandleBattleState for a lost story fight: show the continue screen anyway */
int iArcadeForceContinue(void)
{
    vEnsureInit();
    /* (losing the zombie bonus just goes on to the next fight) */
    return S.bEnabled && S.bContinueOnAnyLoss && iZminiSlot() < 0;
}



void vArcadeLadderCleared(void)
{
    vScoreLadderCleared();
    giClearBanner = 5 * TICKS;
}

/* ---- starting a game -------------------------------------------------------------------------- */
static void vStartArcadeLadder(kgtEngineObject *pMenu, int iPlayer)
{
    vUseCredit();
    giBkGames++;
    vEnter(pMenu);
    vResetObjectsAndSpeed();
    giCurrentStoryStep[0] = -1;
    giCurrentStoryStep[1] = -1;
    gkgtLoadedCharacter[0].iWins = 0;
    gkgtLoadedCharacter[1].iWins = 0;
    giStoryModePlayerIdx = iPlayer;
    giLadderRun++;                      /* (a new random opponent order) */
    giAdapt = giLossRow = 0;
    vScoreRunStart(iPlayer & 1);
    gkgtGameState.kgtGameMode = GAME_MODE_STORY;
    gbStoryMode = 1;
    gkgtGameState.bPaused = 0;
    kgtoNewEngineObject(CHARACTER_SELECT_SCREEN, 0x7f, 0, 0);
    pMenu->iJumpIdx = RESET_IDX;
    vLeave();
}

static void vContinue(kgtEngineObject *pCont)
{
    vUseCredit();
    giBkContinues++;
    vScoreContinue(giStoryModePlayerIdx & 1);
    vEnter(pCont);
    vResetObjectsAndSpeed();
    gkgtGameState.iCurrentRound = giStoryModeCurrentRound;
    gkgtLoadedCharacter[0].iWins = giStoryWinsP1;
    gkgtLoadedCharacter[1].iWins = giStoryWinsP2;
    giCurrentStoryStep[giStoryModeSide]--;
    vProgressStoryMode();
    pCont->iJumpIdx = RESET_IDX;
    vLeave();
    gpContinueObj = NULL;
}

/* ---- challenger -------------------------------------------------------------------------------- */
static int bInLadder(void)
{
    return gkgtGameState.kgtGameMode == GAME_MODE_STORY && gbStoryMode;
}

/* the flow object a challenge interrupts (battle, story demo or character select) */
static kgtEngineObject *pFlowObject(void)
{
    kgtEngineObject *p;
    if ((p = pFindObject(BATTLE_STATE)) != NULL) return p;
    if ((p = pFindObject(STORY_MODE)) != NULL) return p;
    if ((p = pFindObject(CHARACTER_SELECT_SCREEN)) != NULL) return p;
    return NULL;
}

/* bBanner: a fight was interrupted ("HERE COMES A NEW CHALLENGER"); bRematch: the loser of a
   challenger match continued - the ladder that was interrupted stays as it was saved */
static void vStartChallenge(kgtEngineObject *pFlow, int bBanner, int bRematch)
{
    int i, aiStages[50], nStages = 0;

    vUseCredit();
    if (!bRematch) {
        giBkChallenges++;
        giLadderPlayer = giStoryModePlayerIdx & 1;
        vScoreRunStart(giLadderPlayer ^ 1);
        giLadderChar = gkgtGameState.iCharSelect[0];
        giLadderColor = gkgtLoadedCharacter[0].iColor;
        giLadderStep = giCurrentStoryStep[giStoryModeSide];
        giChallengeSavedStage = giConfigTestplayStageNb;
    }
    /* a random stage for the versus match */
    for (i = 0; i < 50; i++)
        if (bNameOk(gkgtKgtSystem.szStageNames[i]) && bFileThere(gkgtKgtSystem.szStageNames[i], ".stage"))
            aiStages[nStages++] = i;
    if (nStages)
        giConfigTestplayStageNb = aiStages[rand() % nStages];

    vHandleStoppingAllWavs(0);
    vEnter(pFlow);
    vResetObjectsAndSpeed();
    gkgtGameState.bPaused = 0;
    gkgtGameState.kgtGameMode = GAME_MODE_VS_SINGLE;
    gbStoryMode = 0;
    gshSysVars[12] = 0;
    for (i = 0; i < 8; i++)
        gkgtLoadedCharacter[i].iOnlineState = 0;
    for (i = 0; i < 2; i++) {
        gkgtLoadedCharacter[i].bCpuControlled = 0;
        gkgtLoadedCharacter[i].iWins = 0;
    }
    gkgtGameState.iGameStateNumber = 2000;
    kgtoNewEngineObject(CHARACTER_SELECT_SCREEN, 0x7f, 0, 0);
    pFlow->iJumpIdx = RESET_IDX;
    vLeave();
    gbChallenge = 1;
    gbChallCont = 0;
    giChallengeBanner = bBanner ? 250 : 0;
}

/* back to the one-player ladder after a challenger match (Mortal Kombat: "the winner continues it
   alone"): winner w, on his own side, with his fighter, at the fight that was interrupted */
static void vResumeLadder(int w, int iChar, int iColor, kgtEngineObject *pFlow)
{
    int i;
    vEnter(pFlow);
    vResetObjectsAndSpeed();            /* (inside the battle object's handler) */
    vHandleStoppingAllWavs(0);
    giConfigTestplayStageNb = giChallengeSavedStage;
    for (i = 0; i < 8; i++) {
        gkgtGameState.iCharSelect[i] = -1;
        gkgtLoadedCharacter[i].bCpuControlled = 0;
    }
    gkgtGameState.bPaused = 0;
    gkgtGameState.kgtGameMode = GAME_MODE_STORY;
    gbStoryMode = 1;
    gshSysVars[12] = 0;                 /* (a finisher's "head off" mark: the faces would delete themselves) */
    giStoryModePlayerIdx = w;
    giStoryModeSide = w;
    gkgtGameState.iCharSelect[0] = iChar;
    iOpenCharacterFile(0, iChar);
    gkgtLoadedCharacter[0].iColor = iColor;
    gkgtLoadedCharacter[0].iWins = 0;
    gkgtLoadedCharacter[1].iWins = 0;
    gkgtGameState.iCurrentRound = 0;
    giCurrentStoryStep[0] = -1;
    giCurrentStoryStep[1] = -1;
    /* replay the step that was interrupted (a join before the first fight: from the start) */
    giCurrentStoryStep[w] = giLadderStep >= 0 ? giLadderStep - 1 : -1;
    gkgtGameState.iGameStateNumber = 4000;
    vProgressStoryMode();
    pFlow->iJumpIdx = RESET_IDX;
    vLeave();
}

/* called from vjmpHandleBattleState at the end of a versus match: the loser may continue (a rematch);
   otherwise the winner goes on with the ladder (vArcadeTick's continue screen decides) */
static int iChallengeOver(void)
{
    int w;
    gbChallenge = 0;
    w = gkgtLoadedCharacter[1].iWins > gkgtLoadedCharacter[0].iWins ? 1 : 0;
    giChallWinner = w;
    giLadderChar = gkgtGameState.iCharSelect[w];      /* (the winner's fighter goes on) */
    giLadderColor = gkgtLoadedCharacter[w].iColor;
    if (S.bContinue) {
        gbChallCont = 1;
        kgtoNewEngineObject(GAME_OVER_SCREEN, 0x7f, 0, 0);
        return 1;
    }
    vScoreRunEnd(w ^ 1);                /* the loser's run is over */
    vResumeLadder(w, giLadderChar, giLadderColor, gpkgtCurrentEngineObject);
    return 1;
}

/* ---- the input filter (input.c) ----------------------------------------------------------------- */
int iArcadeFilterInput(int iSlot, int iInput)
{
    vEnsureInit();
    iInput = iQaInput(iSlot, iInput);
    if (iSlot >= 0 && iSlot < 2)
        giRaw[iSlot] = iInput;
    if (!S.bEnabled)
        return iInput;
    if (!S.bAllowPause)
        iInput &= ~IN_PAUSE;
    if (bMkInputBlocked(iSlot))
        return 0;               /* FINISH HIM: helpless */
    if (giPhase == PH_SELECT && gbSelAuto && !gbStageSel && (gdwFrame & 8))
        iInput |= 0x10;         /* time is up: the highlighted fighter is chosen */
    /* (test: TD_P2WALK: player 2 keeps walking forward, no auto guard) */
    if (giPhase == PH_PLAYING && iSlot == 1 && getenv("TD_TEST") && getenv("TD_P2WALK"))
        iInput |= 2;
    /* (test: TD_P1MOVES=DDDL... moves player 1's cursor, one step per 20 ticks) */
    if (giPhase == PH_SELECT && iSlot >= 0 && iSlot < 2 && !gbStageSel && getenv("TD_TEST") && getenv(iSlot ? "TD_P2MOVES" : "TD_P1MOVES")) {
        static int iStep[2], iDone[2];
        static kgtEngineObject *pFor[2];
        const char *m = getenv(iSlot ? "TD_P2MOVES" : "TD_P1MOVES");
        if (pFor[iSlot] != gpSelObj) { pFor[iSlot] = gpSelObj; iStep[iSlot] = 0; iDone[iSlot] = 0; }
        if (++iStep[iSlot] >= 120 && m[iDone[iSlot]]) {
            char ch = m[iDone[iSlot]];
            if (iStep[iSlot] <= 123)
                iInput |= ch == 'D' ? IN_DOWN : ch == 'U' ? 4 : ch == 'L' ? 1 : ch == 'R' ? 2 : 0x10;
            if (iStep[iSlot] >= 140) { iStep[iSlot] = 119; iDone[iSlot]++; }
        }
    }
    /* (test: TD_P1CHAR=N walks player 1's cursor to fighter N: rows down, then right) */
    if (giPhase == PH_SELECT && iSlot == 0 && !gbStageSel && getenv("TD_TEST") && getenv("TD_P1CHAR")) {
        static int iMoves = -1, iStep;
        static kgtEngineObject *pFor;
        int n = atoi(getenv("TD_P1CHAR"));
        if (pFor != gpSelObj) { pFor = gpSelObj; iMoves = 0; iStep = 0; }
        if (++iStep >= 220 && iMoves < n / 2 + n % 2) {
            if (iStep <= 223) iInput |= iMoves < n / 2 ? IN_DOWN : 1;
            if (iStep >= 240) { iStep = 219; iMoves++; }
        }
    }
    iInput = iMkFilterFinisher(iSlot, iInput);
    iInput = iMkFilterTaunt(iSlot, iInput);
    iInput = iMkFilterTeleport(iSlot, iInput);
    if (iSlot >= 0 && iSlot < 2)
        vSuperJumpInput(iSlot, iInput);
    switch (giPhase) {
    case PH_BOOT:
    case PH_ATTRACT:
    case PH_DEMO_FIGHT:
    case PH_CONTINUE:
    case PH_GAMEOVER:
    case PH_MENU:
    case PH_ENTRY:
        return 0;               /* the arcade layer drives these screens itself */
    }
    return iInput;
}

/* ---- title screen tweaks: hide the mode menu art and its cursor ---------------------------------- */
static int bIsDemoObject(kgtEngineObject *p)
{
    return p->iJumpIdx == READ_SCRIPT && p->iObjectType == DEMO_ENGINE_OBJECT;
}

static kgtEngineObject gDummyCursor;   /* the menu keeps moving "its cursor": let it move this */

static void vTitleTweaks(kgtEngineObject *pMenu)
{
    int i, j;
    if (giProbe != -2 || pMenu->iProcessStep < 2)
        return;
    if (S.bTitleHideCursor && pMenu->iProcessStep == 5
        && (kgtEngineObject *)pMenu->iObjectType != &gDummyCursor) {
        kgtEngineObject *pCursor = (kgtEngineObject *)pMenu->iObjectType;
        if (pCursor >= &gkgtEngineObjects[0] && pCursor < &gkgtEngineObjects[1024])
            pCursor->iJumpIdx = RESET_IDX;
        pMenu->iObjectType = (kgtEngineObjectTypes)(int)&gDummyCursor;
    }
    for (i = 0; i < 1024; i++) {
        kgtEngineObject *p = &gkgtEngineObjects[i];
        if (bIsDemoObject(p)) {
            for (j = 0; S.aiTitleHideSkills[j] >= 0; j++)
                if (p->iSkillIdx == S.aiTitleHideSkills[j])
                    p->iJumpIdx = RESET_IDX;
        }
    }
}

/* F10: one title reload per demo object; probe_base.bmp, then probe_kk_sNNN.bmp with object k
   (skill NNN) hidden, and probe.txt listing them */
static void vProbeTick(kgtEngineObject *pMenu)
{
    static int aiSlots[64], aiSkills[64], n;
    char szName[64];
    int i;
    if (pMenu->iProcessStep < 4)            /* (re)loading the title */
        return;
    giProbeWait++;
    if (giProbeWait == 3) {
        /* list the demo objects of this load, hide the one under test */
        n = 0;
        for (i = 0; i < 1024 && n < 64; i++)
            if (bIsDemoObject(&gkgtEngineObjects[i])) {
                aiSlots[n] = i;
                aiSkills[n++] = gkgtEngineObjects[i].iSkillIdx;
            }
        if (giProbe == -1) {
            FILE *f;
            char szFile[300];
            sprintf(szFile, "%s\\probe.txt", gszCurrentDirectory);
            if ((f = fopen(szFile, "w")) != NULL) {
                for (i = 0; i < n; i++) {
                    kgtEngineObject *p = &gkgtEngineObjects[aiSlots[i]];
                    fprintf(f, "obj %2d slot %4d skill %4d depth %3d x %d y %d\n", i, aiSlots[i], aiSkills[i],
                            p->iDepth, p->iPosX >> 16, p->iPosY >> 16);
                }
                fprintf(f, "title cursor skill %d\n", (unsigned short)gkgtKgtSystem.shSkillIdxTitleCursor);
                fclose(f);
            }
        } else if (giProbe < n) {
            gkgtEngineObjects[aiSlots[giProbe]].iJumpIdx = RESET_IDX;
        }
    }
    if (giProbeWait == 300) {
        if (giProbe == -1)
            strcpy(szName, "probe_base.bmp");
        else
            sprintf(szName, "probe_%02d_s%d.bmp", giProbe, aiSkills[giProbe]);
        vSaveScreenshotAs(szName);
        giProbe++;
        giProbeWait = 0;
        if (giProbe >= n) {
            giProbe = -2;           /* done */
            pMenu->iProcessStep = 2;
        } else {
            pMenu->iProcessStep = 2;
        }
    }
}

/* ================================================================================================
   Operator menu ("service mode", F2 by default): MAME-style settings pages over a frozen game.
   Leaving it restarts the attract mode (credits are kept).
   ================================================================================================ */
enum { MI_VAL, MI_PAGE, MI_ACT, MI_KEY, MI_PAD, MI_INFO, MI_SKEY };
enum { ACT_SAVE_EXIT, ACT_EXIT, ACT_DEFAULTS, ACT_QUIT, ACT_BK_RESET, ACT_HS_RESET, ACT_BACK, ACT_PADSETUP1, ACT_PADSETUP2, ACT_MOVEF_BASE = 100 };
void vPlatPadLearnStart(int iPlayer);
int iPlatPadLearnRead(int iPlayer, char *szOut, int iLen);
void vPlatPadDebug(int iPlayer, char *sz, int iLen);
void vPlatPadLearnApply(int iPlayer, char aszEl[12][16]);
static int giPadWiz, giWizStep, gbWizReleased;     /* controller setup: player + 1, step 0-11 */
static char gaszWiz[12][16];
static const char *const gaszWizStep[12] = { "UP", "DOWN", "LEFT", "RIGHT", "KICK", "HEAVY PUNCH", "TAUNT",
    "LIGHT PUNCH", "MEDIUM PUNCH", "DODGE", "START", "COIN" };
/* Common-sense prompt order for the controller setup wizard (maps step 0..11 -> internal slot 0..11):
   UP, DOWN, LEFT, RIGHT, LIGHT PUNCH, MEDIUM PUNCH, HEAVY PUNCH, KICK, DODGE, TAUNT, START, COIN */
static const int gaiWizOrder[12] = { 0, 1, 2, 3, 7, 8, 5, 4, 9, 6, 10, 11 };
static const char *const gaszWizHint[12] = {
    "JOYSTICK / D-PAD UP  (JUMP)", "JOYSTICK / D-PAD DOWN  (CROUCH)", "JOYSTICK / D-PAD LEFT", "JOYSTICK / D-PAD RIGHT",
    "THE KICK - DOWN + KICK = LOW KICK  (FATALITY #2)",
    "BIG SLOW SWING / WEAPON HIT - DOWN + HEAVY = UPPERCUT",
    "TAUNT  (SUPERS: DOWN, FORWARD + LP + HP)",
    "FAST JAB / SLASH  (ALSO PICKS FATALITY #1)",
    "FORWARD LUNGING SWING / STAB - MID STRENGTH",
    "DODGE / SIDESTEP",
    "START BUTTON  (JOIN / START GAME)",
    "COIN / SELECT BUTTON  (INSERT CREDIT)" };
enum { PG_MAIN, PG_GAME, PG_COIN, PG_SOUND, PG_DISPLAY, PG_ATTRACT, PG_MECH, PG_CONTROLS, PG_TEST, PG_BOOK, PG_MOVELIST, PG_MOVES, PG_COUNT };

/* ---- fighter move lists and classic MK fatality commands (shared by MOVE LIST menu and NORMAL fatality matcher) ---- */
typedef struct {
    const char *szName;
    const char *szInput;
} MoveEntry;

typedef struct {
    const char *szMatch;        /* prefix match against kgtCore.szName (case-insensitive) */
    const char *szTitle;        /* display name */
    const char *szFat1Cmd;      /* NORMAL mode MK command for Fatality 1 (original Finisher) */
    const char *szFat2Name;     /* Fatality 2 (custom fatality) name */
    const char *szFat2Cmd;      /* NORMAL mode MK command for Fatality 2 */
    const char *szSup1Name;     /* Super 1 (D, F, LP+HP in MvC mode) */
    const char *szSup1Orig;     /* original input if MvC Supers is OFF */
    const char *szSup2Name;     /* Super 2 (D, B, LP+HP in MvC mode), NULL if none */
    const char *szSup2Orig;
    MoveEntry aSpecials[10];    /* terminated by { NULL, NULL } */
} FighterMoves;

#define STAGE_FAT_CMD "D, D, D, HP"

static const FighterMoves gaFighterMoves[] = {
    { "Leatherface", "LEATHERFACE", "F, F, D, HP", "CHAINSAW MASSACRE", "B, F, F, K",
      "SUPER GRAB", "D, F, D, F, MP", "SPINNING SAW", "D, F, D, F, HP",
      { { "THUNDER SAW", "F, D, F, HP" }, { "HAMMER THROW", "D, F, HP" }, { "SPIN MOVE", "DB, DF, MP" },
        { "CHASE", "B, D, B, MP" }, { "SETUP TRAP", "D, B, MP" }, { "GRAB", "D, F, LP" }, { NULL, NULL } } },
    { "Freddy", "FREDDY KRUEGER", "B, B, D, HP", "THE WORM", "D, F, B, K",
      "WORM", "D, F, D, F, HP", "FIRE", "D, F, D, F, MP",
      { { "GROUND CLAWS", "D, B, HP" }, { "MULTI SCRATCH", "F, D, F, MP" }, { "SUPER UPPERCUT", "F, D, F, HP" },
        { "SLIME", "D, B, MP" }, { "LONG ARM", "B, F, MP" }, { "TELEPORT PUNCH", "D, B, HP / LP" },
        { "GRAB", "D, F, LP" }, { NULL, NULL } } },
    { "Ash", "ASH", "F, D, F, HP", "BOOMSTICK", "B, B, F, K",
      "SUPER", "D, F, D, F, MP", "SUPER 2", "D, F, D, F, K",
      { { "SHOTGUN", "D, F, HP" }, { "SUPER PUNCH", "B, F, HP" }, { "SUPER UPPERCUT", "DB, DF, MP" },
        { "SPELL", "D, B, LP" }, { "GRAB", "D, F, LP" }, { NULL, NULL } } },
    { "Michael", "MICHAEL MYERS", "D, D, F, LP", "SHAPE OF EVIL", "B, F, D, K",
      "SUPER", "D, F, D, F, HP", "SUPER 2", "D, F, D, F, K",
      { { "TOMBSTONE", "D, F, MP" }, { "SLICE", "DB, DF, HP" }, { "UP SLICE", "DB, DF, MP" },
        { "CHARGE", "HOLD B, F, K" }, { "AIR GRAB", "F, D, F, K" }, { "CEILING DODGE", "D, U" },
        { "GRAB", "D, F, LP" }, { NULL, NULL } } },
    { "Chucky", "CHUCKY", "F, B, F, LP", "WANNA PLAY?", "D, B, F, K",
      "SUPER", "D, F, D, F, HP", "NAIL GUN UNLEASH", "D, F, D, F, MP",
      { { "NAILGUN", "D, F, MP" }, { "VOODOO DOLL", "D, B, LP" }, { "ROLL", "DB, DF, K" },
        { "JUMP WALL", "DF, DB, K" }, { "GRAB / AIR GRAB", "D, F, LP" }, { NULL, NULL } } },
    { "Jason Classic", "JASON CLASSIC", "B, F, F, HP", "KI KI KI", "D, D, B, K",
      "SUPER", "D, F, D, F, HP", NULL, NULL,
      { { "HARPOON", "D, F, MP" }, { "REACHING AXE", "DB, DF, HP" }, { "THROW WEAPON", "F, D, F, HP" },
        { "AIR LAUNCHER", "F, D, F, K" }, { "SWITCH WEAPON", "DF, DB, LP" }, { "GRAB", "D, F, LP" },
        { NULL, NULL } } },
    { "Ghostface", "GHOSTFACE", "B, D, F, MP", "FAVORITE SCARY MOVIE", "F, F, B, K",
      "SUPER", "D, F, D, F, MP", "SUPER 2", "D, F, D, F, HP",
      { { "CALL STRIKER", "D, B, MP" }, { "RUSH STAB", "DB, DF, HP" }, { "SAMOURAI", "DB, DF, MP" },
        { "KNIFE UPPERCUT", "F, D, F, HP" }, { "DISAPPEAR", "B, D, B, K" }, { "GRAB", "D, F, LP" },
        { NULL, NULL } } },
    { "Tall", "TALL MAN", "B, B, F, MP", "THE SPHERE", "F, D, B, K",
      "SQUAD SPHERE", "D, F, D, F, MP", NULL, NULL,
      { { "SPHERE BLADE", "D, F, HP" }, { "MINE SPHERE", "DF, DB, HP" }, { "CALL DWARF", "DB, DF, K" },
        { "TELEKINETIC GRAB", "DF, DB, LP" }, { "GRAB", "D, F, LP" }, { NULL, NULL } } },
    { "Maniac Cop", "MANIAC COP", "F, F, B, HP", "RIGHT TO REMAIN SILENT", "B, D, B, K",
      "SUPER", "D, F, D, F, HP", "SUPER 2", "D, F, D, F, MP",
      { { "SHOTGUN", "F, D, F, MP" }, { "CHARGE", "B, F, K" }, { "SUPER SWING", "DB, DF, MP" },
        { "TASER", "DF, DB, MP" }, { "CORDELL COUNTER", "DF, DB, HP" }, { "GRAB", "D, F, LP" },
        { NULL, NULL } } },
    { "Candyman", "CANDYMAN", "D, F, F, MP", "SWEETS TO THE SWEET", "B, B, D, K",
      "SUPER", "D, F, D, F, MP", "SUPER 2", "D, B, D, B, HP",
      { { "RELEASE BEES", "D, F, MP" }, { "POUNCE", "B, F, MP" }, { "SUPER THROW", "F, D, F, HP" },
        { "TELEPORT", "B, D, B, K" }, { "TELEPORT DIVE", "B, D, B, MP" }, { "GRAB", "D, F, LP" },
        { NULL, NULL } } },
    { "Undead Jason", "UNDEAD JASON", "F, B, B, HP", "TORN IN HALF", "D, F, D, K",
      "SUPER", "D, F, D, F, HP", "SUPER 2", "D, B, D, B, HP",
      { { "THROW KNIFE", "D, F, MP" }, { "BIG SLASH", "DB, DF, HP" }, { "BIG SWING", "DB, DF, MP" },
        { "HELPER BOW", "D, B, MP" }, { "RECHARGE", "DF, DB, K" }, { "GRAB", "D, F, LP" },
        { NULL, NULL } } },
    { "Herbert", "HERBERT WEST", "D, B, D, LP", "RE-ANIMATED", "F, B, F, K",
      "TERMINATE EXPERIMENT", "D, F, D, F, LP", "CALLING DR. HILL", "D, F, D, F, MP",
      { { "THROW ACID", "D, F, HP" }, { "THROW HEAD", "D, B, LP" }, { "SHOVEL SWING", "DF, DB, HP" },
        { "DEFIB", "D, B, MP" }, { "AUTO BOOST", "D, D, LP" }, { "GRAB", "D, F, LP" },
        { NULL, NULL } } },
    { "Pinhead", "PINHEAD", "B, D, B, MP", "HARVEST TIME", "F, D, F, K",
      "UNLEASH 1", "D, F, D, F, MP", "UNLEASH 2", "D, B, D, B, HP",
      { { "CHAIN A", "D, F, MP" }, { "CHAIN B", "F, D, F, MP" }, { "CHAIN C", "B, D, B, MP" },
        { "CHAIN HELPER", "D, B, MP" }, { "TELEPORT", "F, D, F, HP" }, { "COUNTER", "DF, DB, HP" },
        { "TELE GRAB", "DB, DF, LP" }, { "GRAB", "D, F, LP" }, { NULL, NULL } } },
    { "Pumpkin", "PUMPKINHEAD", "D, F, B, HP", "VENGEANCE", "B, F, B, K",
      "UNLEASHED 1", "D, F, D, F, LP", "UNLEASHED 2", "D, F, D, F, MP",
      { { "EARTHQUAKE STOMP", "B, D, B, HP" }, { "LEAP AND STOMP", "DB, DF, K" }, { "HELPER", "DB, DF, MP" },
        { "ANTI-AIR GRAB", "F, D, F, MP" }, { "GRAB", "D, F, LP" }, { NULL, NULL } } }
};
#define NUM_FIGHTER_MOVES ((int)(sizeof(gaFighterMoves) / sizeof(gaFighterMoves[0])))

static const FighterMoves *pFighterMovesFor(const char *szName)
{
    int i;
    if (!szName || !szName[0])
        return NULL;
    for (i = 0; i < NUM_FIGHTER_MOVES; i++)
        if (_strnicmp(szName, gaFighterMoves[i].szMatch, strlen(gaFighterMoves[i].szMatch)) == 0)
            return &gaFighterMoves[i];
    return NULL;
}
static int giMoveFighter, giMoveScroll;

typedef struct MI {
    const char *szLabel;
    int iType;
    int *p;
    int iMin, iMax, iStep;
    const char *const *aszNames;
    int iArg;
} MI;

static const char *const gaszOffOn[] = { "OFF", "ON" };
static const char *const gaszFatInput[] = { "EASY", "NORMAL" };
static const char *const gaszDiff[] = { "", "1 EASIEST", "2 VERY EASY", "3 EASY", "4 NORMAL", "5 MEDIUM HARD", "6 HARD", "7 VERY HARD", "8 HARDEST" };
static const char *const gaszRounds[] = { "GAME DEFAULT", "1", "2", "3" };
static const char *const gaszTime[] = { "GAME DEFAULT", "30 SEC", "45 SEC", "60 SEC", "75 SEC", "90 SEC", "99 SEC" };
static const char *const gaszCrt[] = { "OFF (CLEAN)", "FLAT CRT", "CURVED CRT", "CRT ROYALE", "CRT ROYALE CURVED", "CRT ROYALE ARCADE" };
static const char *const gaszWide[] = { "4:3 (ORIGINAL)", "3:2", "16:10", "16:9", "21:9", "AUTO (MONITOR)" };
static const char *const gaszRoyFit[] = { "PIXEL PERFECT", "FULL HEIGHT" };
static const char *const gaszWin[] = { "FULL SCREEN", "WINDOW" };
static const char *const gaszCpuPace[] = { "ORIGINAL (NONSTOP)", "NORMAL", "RELAXED" };
static const char *const gaszBlood[] = { "GAME'S OWN", "MORE", "MORTAL KOMBAT", "BUCKETS" };
static const char *const gaszCpuCombo[] = { "ORIGINAL", "1 HIT", "2 HITS", "3 HITS", "4 HITS", "5 HITS", "6 HITS" };
static const char *const gaszJuggle[] = { "100% (FULL)", "75%", "50%", "25% (UMK3)" };
static const char *const gaszShake[] = { "ANY DIRECTION", "MK (UP / DOWN)" };
static const char *const gaszDemoLen[] = { "WHOLE MATCH", "30 SEC", "1 MIN", "1 MIN 30", "2 MIN", "2 MIN 30", "3 MIN", "3 MIN 30", "4 MIN", "4 MIN 30", "5 MIN" };
static const char *gaszPageTitle[PG_COUNT] = { "OPERATOR MENU", "GAME SETTINGS", "COIN / CREDIT SETTINGS", "SOUND SETTINGS",
    "DISPLAY SETTINGS", "ATTRACT MODE", "FIGHT MECHANICS", "CONTROLS", "INPUT TEST", "BOOKKEEPING", "MOVE LIST", "MOVE LIST" };

static int gbMenu, giMenuPage, giMenuSel, giMenuTop;
static int giCapture;           /* 0 none, 1 key, 2 pad button, 3 start/coin key */
static int giCaptureArg, gbCaptureReleased;
static int giNavLast, giNavRepeat;
static int gbPrevService;
static int giZero;              /* for info rows */

static int iPageItems(int iPage, MI *a)
{
    int n = 0;
#define V(l, ptr, mn, mx, st, nm) a[n++] = (MI){ l, MI_VAL, ptr, mn, mx, st, nm, 0 }
#define PG(l, pg) a[n++] = (MI){ l, MI_PAGE, NULL, 0, 0, 0, NULL, pg }
#define ACT(l, id) a[n++] = (MI){ l, MI_ACT, NULL, 0, 0, 0, NULL, id }
#define INFO(l, ptr) a[n++] = (MI){ l, MI_INFO, ptr, 0, 0, 0, NULL, 0 }
    switch (iPage) {
    case PG_MAIN:
        PG("GAME SETTINGS", PG_GAME);
        PG("COIN / CREDIT SETTINGS", PG_COIN);
        PG("SOUND SETTINGS", PG_SOUND);
        PG("DISPLAY SETTINGS", PG_DISPLAY);
        PG("ATTRACT MODE", PG_ATTRACT);
        PG("FIGHT MECHANICS", PG_MECH);
        PG("CONTROLS", PG_CONTROLS);
        PG("INPUT TEST", PG_TEST);
        PG("BOOKKEEPING", PG_BOOK);
        PG("MOVE LIST", PG_MOVELIST);
        ACT("RESTORE FACTORY SETTINGS", ACT_DEFAULTS);
        ACT("SAVE AND EXIT", ACT_SAVE_EXIT);
        ACT("EXIT WITHOUT SAVING", ACT_EXIT);
        ACT("QUIT GAME", ACT_QUIT);
        return n;
    case PG_GAME:
        V("DIFFICULTY", &S.iDifficulty, 1, 8, 1, gaszDiff);
        V("DAMAGE (PERCENT)", &S.iDamagePct, 50, 300, 10, NULL);
        V("CPU PACE", &S.iCpuPace, 0, 2, 1, gaszCpuPace);
        V("CPU COMBO LENGTH", &S.iCpuCombo, 0, 6, 1, gaszCpuCombo);
        V("CPU NEVER DODGES", &S.bCpuNoDodge, 0, 1, 1, gaszOffOn);
        V("CPU SMART AI", &S.bCpuBrain, 0, 1, 1, gaszOffOn);
        V("CPU LEARNS YOUR MOVES", &S.bCpuLearn, 0, 1, 1, gaszOffOn);
        V("CPU ADAPTS EACH ROUND", &S.bCpuAdapt, 0, 1, 1, gaszOffOn);
        V("CHOOSE YOUR NIGHTMARE", &S.bTowers, 0, 1, 1, gaszOffOn);
        V("ROUNDS TO WIN (ARCADE)", &S.iRounds, 0, 3, 1, gaszRounds);
        V("ROUNDS TO WIN (VERSUS)", &S.iVsRounds, 1, 3, 1, NULL);
        V("DIFFICULTY RISES UP THE LADDER", &S.bLadderRamp, 0, 1, 1, gaszOffOn);
        V("SELECT TIME LIMIT (SEC)", &S.iSelectSeconds, 0, 60, 5, NULL);
        V("ROUND TIME", &S.iRoundTime, 0, ROUND_TIMES - 1, 1, gaszTime);
        V("CONTINUE", &S.bContinue, 0, 1, 1, gaszOffOn);
        V("CONTINUE TIMER", &S.iContinueSeconds, 5, 30, 1, NULL);
        V("CONTINUE AFTER ANY LOSS", &S.bContinueOnAnyLoss, 0, 1, 1, gaszOffOn);
        V("PAUSE BUTTON", &S.bAllowPause, 0, 1, 1, gaszOffOn);
        V("CONTINUE KEEPS SCORE", &S.bContinueKeepsScore, 0, 1, 1, gaszOffOn);
        break;
    case PG_COIN:
        V("FREE PLAY", &S.bFreePlay, 0, 1, 1, gaszOffOn);
        V("COINS PER CREDIT", &S.iCoinsPerCredit, 1, 9, 1, NULL);
        V("MAXIMUM CREDITS", &S.iMaxCredits, 1, 99, 1, NULL);
        V("ATTACK BUTTONS START", &S.bButtonsStart, 0, 1, 1, gaszOffOn);
        V("SHOW CREDITS", &S.bShowCredits, 0, 1, 1, gaszOffOn);
        break;
    case PG_SOUND:
        V("MASTER VOLUME", &S.iVolMaster, 0, 100, 5, NULL);
        V("MUSIC VOLUME", &S.iVolMusic, 0, 100, 5, NULL);
        V("EFFECTS VOLUME", &S.iVolSfx, 0, 100, 5, NULL);
        V("ATTRACT MODE SOUND", &S.bAttractSound, 0, 1, 1, gaszOffOn);
        V("ANNOUNCER EXTRAS", &S.bMkVoice, 0, 1, 1, gaszOffOn);
        V("STEREO PANNING", &S.bSndPan, 0, 1, 1, gaszOffOn);
        break;
    case PG_DISPLAY:
        V("ASPECT RATIO", &S.iWide, 0, 5, 1, gaszWide);
        V("WINDOW MODE (F4)", &S.bWindowed, 0, 1, 1, gaszWin);
        V("SCREEN ZOOM (PERCENT)", &S.iScreenSize, 60, 100, 1, NULL);
        V("MOTION SMOOTHING", &S.bSmooth, 0, 1, 1, gaszOffOn);
        V("STAGE VIGNETTE", &S.bVignette, 0, 1, 1, gaszOffOn);
        V("CRT EFFECT", &S.iCrtMode, 0, 5, 1, gaszCrt);
        if (S.iCrtMode >= 3)
            V("CRT ROYALE SCALING", &S.iRoyaleFit, 0, 1, 1, gaszRoyFit);
        if (S.iCrtMode == 1 || S.iCrtMode == 2) {
            V("SCANLINES", &S.iScan, 0, 100, 5, NULL);
            V("PHOSPHOR MASK", &S.iMask, 0, 100, 5, NULL);
            V("GLOW", &S.iGlow, 0, 100, 5, NULL);
            V("BRIGHTNESS", &S.iBright, 50, 150, 5, NULL);
            V("SCREEN CURVATURE", &S.iCurve, 0, 100, 5, NULL);
            V("SCREEN TILT", &S.iTilt, 0, 100, 5, NULL);
        }
        break;
    case PG_ATTRACT:
        V("DEMO FIGHTS", &S.bAttractDemoFights, 0, 1, 1, gaszOffOn);
        V("TITLE TIME (SEC)", &S.iAttractTitleSeconds, 5, 120, 5, NULL);
        V("DEMO FIGHT LENGTH", &S.iDemoFightLength, 0, 10, 1, gaszDemoLen);
        V("DEMO FIGHT ROUNDS TO WIN", &S.iDemoFightRounds, 1, 3, 1, NULL);
        V("HIGH SCORE TABLE", &S.bShowHiScores, 0, 1, 1, gaszOffOn);
        V("TITLE VIDEO (TITLE.MP4)", &S.bTitleVideo, 0, 1, 1, gaszOffOn);
        V("FATALITY DEMONSTRATIONS", &S.bFatDemo, 0, 1, 1, gaszOffOn);
        break;
    case PG_MECH:
        V("INPUT ASSIST", &S.bMechInput, 0, 1, 1, gaszOffOn);
        V("COMBO DAMAGE SCALING", &S.bMechScaling, 0, 1, 1, gaszOffOn);
        V("INFINITE PROTECTION", &S.bMechInfinite, 0, 1, 1, gaszOffOn);
        V("JUMP-INS HIT HIGH", &S.bMechOverhead, 0, 1, 1, gaszOffOn);
        V("CHIP DAMAGE CAN KO", &S.bMechChipKO, 0, 1, 1, gaszOffOn);
        V("THROW PROTECTION", &S.bMechThrowProt, 0, 1, 1, gaszOffOn);
        V("THROW ESCAPE (HOLD AWAY)", &S.bMechThrowEscape, 0, 1, 1, gaszOffOn);
        V("BLOCK BREAKS ON A KO CHIP", &S.bMechBlockBreak, 0, 1, 1, gaszOffOn);
        V("JUGGLE DAMAGE", &S.iJuggleDmg, 0, 3, 1, gaszJuggle);
        V("CORNER PUSH-OUT", &S.bMechCornerOut, 0, 1, 1, gaszOffOn);
        V("COMBO DAMAGE DISPLAY", &S.bComboPct, 0, 1, 1, gaszOffOn);
        V("WIN MESSAGES", &S.bMkMsgs, 0, 1, 1, gaszOffOn);
        V("KOMBAT KODES (VERSUS)", &S.bKodes, 0, 1, 1, gaszOffOn);
        V("SCREEN SHAKE", &S.iShakeStyle, 0, 1, 1, gaszShake);
        V("MK: IMPACT SHAKE", &S.bMkImpact, 0, 1, 1, gaszOffOn);
        V("MK: RUN (TAP TAP FORWARD)", &S.bMkRun, 0, 1, 1, gaszOffOn);
        V("MK: UPPERCUT (DOWN + HP)", &S.bMkUppercut, 0, 1, 1, gaszOffOn);
        V("MK: FINISH HIM + FINISHER", &S.bMkFinish, 0, 1, 1, gaszOffOn);
        V("FATALITIES", &S.iFatalityInput, 0, 1, 1, gaszFatInput);
        V("FINISH HIM TIME (SEC)", &S.iFinishSecs, 3, 10, 1, NULL);
        V("STAGE FATALITIES", &S.bStageFat, 0, 1, 1, gaszOffOn);
        V("TAUNT CAN BE CANCELLED", &S.bMkTaunt, 0, 1, 1, gaszOffOn);
        V("FREDDY TELEPORT PUNCH", &S.bMkTeleport, 0, 1, 1, gaszOffOn);
        V("BLOOD", &S.iBlood, 0, 3, 1, gaszBlood);
        V("SUPER JUMP (DOWN, UP)", &S.bSuperJump, 0, 1, 1, gaszOffOn);
        V("MVC SUPERS (1 BAR)", &S.bSupers, 0, 1, 1, gaszOffOn);
        V("FATALITY MODE (TEST)", &S.bFatalityMode, 0, 1, 1, gaszOffOn);
        V("ENDING MODE (TEST)", &S.bEndingMode, 0, 1, 1, gaszOffOn);
        break;
    case PG_CONTROLS: {
        static const char *aszK[10] = { "UP", "LEFT", "DOWN", "RIGHT", "A KICK", "B HEAVY PUNCH", "C TAUNT", "D LIGHT PUNCH", "E MED PUNCH", "F DODGE" };
        static char aszLbl[2][18][24];
        int pl, k;
        ACT("P1 CONTROLLER SETUP", ACT_PADSETUP1);
        ACT("P2 CONTROLLER SETUP", ACT_PADSETUP2);
        V("SWAP CONTROLLERS 1/2", &S.bPadSwap, 0, 1, 1, gaszOffOn);
        for (pl = 0; pl < 2; pl++) {
            for (k = 0; k < 10; k++) {
                sprintf(aszLbl[pl][k], "P%d KEY %s", pl + 1, aszK[k]);
                a[n++] = (MI){ aszLbl[pl][k], MI_KEY, NULL, 0, 0, 0, NULL, pl * 16 + k };
            }
            sprintf(aszLbl[pl][10], "P%d KEY START", pl + 1);
            a[n++] = (MI){ aszLbl[pl][10], MI_SKEY, &S.iStartKey[pl], 0, 0, 0, NULL, 0 };
            sprintf(aszLbl[pl][11], "P%d KEY COIN", pl + 1);
            a[n++] = (MI){ aszLbl[pl][11], MI_SKEY, &S.iCoinKey[pl], 0, 0, 0, NULL, 0 };
            for (k = 0; k < 6; k++) {
                sprintf(aszLbl[pl][12 + k], "P%d PAD %s", pl + 1, aszK[4 + k]);
                a[n++] = (MI){ aszLbl[pl][12 + k], MI_PAD, NULL, 0, 0, 0, NULL, pl * 16 + k };
            }
            {
                static char aszPS[2][2][24];
                sprintf(aszPS[pl][0], "P%d PAD START", pl + 1);
                a[n++] = (MI){ aszPS[pl][0], MI_PAD, NULL, 0, 0, 0, NULL, pl * 16 + 6 };
                sprintf(aszPS[pl][1], "P%d PAD COIN", pl + 1);
                a[n++] = (MI){ aszPS[pl][1], MI_PAD, NULL, 0, 0, 0, NULL, pl * 16 + 7 };
            }
        }
        break;
    }
    case PG_TEST:
        break;
    case PG_BOOK:
        INFO("COINS", &giBkCoins);
        INFO("GAMES STARTED", &giBkGames);
        INFO("CONTINUES", &giBkContinues);
        INFO("CHALLENGERS", &giBkChallenges);
        INFO("PLAY TIME (MINUTES)", &giBkMinutes);
        {   /* fighters picked */
            static char aszPick[50][32];
            int i;
            for (i = 0; i < 50; i++) {
                if (!bNameOk(gkgtKgtSystem.szCharacterNames[i]) || !(gkgtKgtSystem.cCharacterModeFlags[i] & 2)
                    || !bFileThere(gkgtKgtSystem.szCharacterNames[i], ".player"))
                    continue;
                vUpper(aszPick[i], gkgtKgtSystem.szCharacterNames[i], 18);
                strcat(aszPick[i], " PICKED");
                INFO(aszPick[i], &giBkPicks[i]);
            }
        }
        ACT("RESET COUNTERS", ACT_BK_RESET);
        ACT("RESET HIGH SCORES", ACT_HS_RESET);
        break;
    case PG_MOVELIST: {
        int i;
        for (i = 0; i < NUM_FIGHTER_MOVES; i++)
            ACT(gaFighterMoves[i].szTitle, ACT_MOVEF_BASE + i);
        break;
    }
    case PG_MOVES:
        break;
    }
    ACT("BACK", ACT_BACK);
    return n;
#undef V
#undef PG
#undef ACT
#undef INFO
}

static const char *szKeyName(int vk)
{
    static char sz[64];
    UINT sc;
    if (vk <= 0)
        return "-";
    sc = MapVirtualKeyA(vk, MAPVK_VK_TO_VSC);
    switch (vk) {   /* extended keys get their proper names */
    case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN: case VK_INSERT: case VK_DELETE:
    case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT: case VK_DIVIDE: case VK_RCONTROL: case VK_RMENU:
        sc |= 0x100;
    }
    if (!GetKeyNameTextA((LONG)(sc << 16), sz, sizeof(sz)))
        sprintf(sz, "KEY %d", vk);
    CharUpperA(sz);
    return sz;
}

/* navigation: bit 0 up, 1 down, 2 left, 3 right, 4 ok, 5 back */
static int iMenuNavRaw(void)
{
    int n = 0, pl;
    if (bKeyDown(VK_UP)) n |= 1;
    if (bKeyDown(VK_DOWN)) n |= 2;
    if (bKeyDown(VK_LEFT)) n |= 4;
    if (bKeyDown(VK_RIGHT)) n |= 8;
    if (bKeyDown(VK_RETURN)) n |= 16;
    if (bKeyDown(VK_ESCAPE) || bKeyDown(VK_BACK)) n |= 32;
    for (pl = 0; pl < 2; pl++) {
        int i = iPlatPadInput(pl, 1), k;
        BYTE *lay = gcKeyboardControlsSets[pl];
        if (bKeyDown(lay[0])) i |= 4;
        if (bKeyDown(lay[2])) i |= 8;
        if (bKeyDown(lay[1])) i |= 1;
        if (bKeyDown(lay[3])) i |= 2;
        for (k = 0; k < 6; k++)
            if (bKeyDown(lay[4 + k])) i |= 0x10 << k;
        if (i & 4) n |= 1;
        if (i & 8) n |= 2;
        if (i & 1) n |= 4;
        if (i & 2) n |= 8;
        if (i & 0x3f0) n |= 16;
        if (bPlatPadStart(pl) || bKeyDown(S.iStartKey[pl])) n |= 16;
    }
    return n;
}

static int iMenuNav(void)
{
    int n = iMenuNavRaw(), e = n & ~giNavLast;
    if (n && n == giNavLast) {
        if (++giNavRepeat > 30 && giNavRepeat % 6 == 0)
            e |= n & 15;        /* auto-repeat the directions */
    } else {
        giNavRepeat = 0;
    }
    giNavLast = n;
    return e;
}

static int gbMenuResetNeeded;

static void vMenuOpen(void)
{
    gbMenu = 1;
    gbMenuResetNeeded = 0;
    giMenuPage = PG_MAIN;
    giMenuSel = 0;
    giMenuTop = 0;
    giCapture = 0;
    giNavLast = iMenuNavRaw();          /* the keys held right now don't count */
    S.bWindowed = !iPlatIsFullscreen(); /* (F4 may have changed it) */
    if (giPhase == PH_ATTRACT || gbDemoFight) {
        vHandleStoppingAllWavs(0);
        vVideoStop();
    }
}

static void vMenuClose(void)
{
    kgtEngineObject *p;
    gbMenu = 0;
    /* if the player opened the menu mid-game (e.g. Move List, volume, display), resume the match */
    if (giPhase != PH_ATTRACT && !gbDemoFight && !gbMenuResetNeeded)
        return;
    /* restart from the attract mode, as an arcade board does after its test mode */
    if (gbDemoFight)
        vEndDemoFight();
    if (gbChallenge || gbChallCont) {
        gbChallenge = 0;
        gbChallCont = 0;
        giConfigTestplayStageNb = giChallengeSavedStage;
    }
    giChallengeBanner = 0;
    gpContinueObj = NULL;
    giGameOverTicks = 0;
    p = pFindObject(MENU_TRAVERSAL);
    if (!p) p = pFindObject(BATTLE_STATE);
    if (!p) p = pFindObject(CHARACTER_SELECT_SCREEN);
    if (!p) p = pFindObject(GAME_OVER_SCREEN);
    if (!p) p = pFindObject(STORY_MODE);
    if (!p) p = pFindObject(DISPLAY_TITLE_SCREEN);
    vGoToAttract(p, 2);
    giPhase = PH_ATTRACT;
}

static void vRestoreDefaults(void)
{
    static const int aiPadDef[8] = { 2, 3, 10, 0, 1, 101, 6, 4 };
    char szIni[300];
    int pl, k;
    vIniPath(szIni);
    WritePrivateProfileStringA("Arcade", NULL, NULL, szIni);   /* the whole section */
    for (pl = 0; pl < 2; pl++)
        for (k = 0; k < 8; k++)
            giPadMap[pl][k] = aiPadDef[k];
    vLoadSettings();
    vApplySettings();
}

static void vMenuAction(int iAct)
{
    switch (iAct) {
    case ACT_BACK:
        if (giMenuPage == PG_MAIN) {
            vMenuAction(ACT_EXIT);
        } else if (giMenuPage == PG_MOVES) {
            giMenuPage = PG_MOVELIST;
            giMenuSel = giMoveFighter;
            giMenuTop = 0;
        } else {
            giMenuSel = giMenuPage - 1;     /* back to the page's line in the main list */
            giMenuPage = PG_MAIN;
            giMenuTop = 0;
        }
        break;
    case ACT_SAVE_EXIT:
        vSaveSettings();
        vSaveBookkeeping();
        vMenuClose();
        break;
    case ACT_EXIT:
        vLoadSettings();                    /* undo the changes */
        vLoadGameConfig();                  /* (keyboard layouts) */
        vApplySettings();
        vPlatWindowStyle(ghWnd, !S.bWindowed);  /* (window mode, shape or resolution may have changed) */
        vMenuClose();
        break;
    case ACT_DEFAULTS:
        vRestoreDefaults();
        gbMenuResetNeeded = 1;
        break;
    case ACT_PADSETUP1:
    case ACT_PADSETUP2:
        if (strcmp(szPlatPadName(iAct == ACT_PADSETUP1 ? 0 : 1), "NONE") == 0)
            break;                          /* (no controller there) */
        giPadWiz = iAct == ACT_PADSETUP1 ? 1 : 2;
        giWizStep = 0;
        gbWizReleased = 0;
        memset(gaszWiz, 0, sizeof(gaszWiz));
        vPlatPadLearnStart(giPadWiz - 1);
        break;
    case ACT_QUIT:
        vSaveBookkeeping();
        PostQuitMessage(0);
        break;
    case ACT_HS_RESET:
        vHiReset();
        break;
    case ACT_BK_RESET:
        giBkCoins = giBkGames = giBkContinues = giBkChallenges = giBkMinutes = 0;
        memset(giBkPicks, 0, sizeof(giBkPicks));
        break;
    default:
        if (iAct >= ACT_MOVEF_BASE && iAct < ACT_MOVEF_BASE + NUM_FIGHTER_MOVES) {
            giMoveFighter = iAct - ACT_MOVEF_BASE;
            giMoveScroll = 0;
            giMenuPage = PG_MOVES;
        }
        break;
    }
}

/* one tick of the menu (the game is frozen) */
static void vMenuTick(void)
{
    MI a[64];
    int n = iPageItems(giMenuPage, a), nav;
    MI *it;

    /* controller setup: each control in turn (ESC cancels, SPACE skips one) */
    if (giPadWiz) {
        char sz[16];
        int pl = giPadWiz - 1, bHeld = iPlatPadLearnRead(pl, sz, sizeof(sz));
        static int bSpaceLast = 1;
        int bSpace = bKeyDown(VK_SPACE);
        if (bKeyDown(VK_ESCAPE)) {
            giPadWiz = 0;
            giNavLast = iMenuNavRaw();
            return;
        }
        if (!gbWizReleased) {
            gbWizReleased = !bHeld && !bSpace;
            bSpaceLast = bSpace;
            return;
        }
        if (bSpace && !bSpaceLast) {
            gaszWiz[gaiWizOrder[giWizStep]][0] = 0;
            giWizStep++;
            gbWizReleased = 0;
        } else if (bHeld) {
            int iSlot = gaiWizOrder[giWizStep];
            snprintf(gaszWiz[iSlot], sizeof(gaszWiz[0]), "%s", sz);
            giWizStep++;
            gbWizReleased = 0;
        }
        bSpaceLast = bSpace;
        if (giWizStep >= 12) {
            vPlatPadLearnApply(pl, gaszWiz);
            giPadWiz = 0;
            giNavLast = iMenuNavRaw();
        }
        return;
    }
    /* waiting for a key / button to assign */
    if (giCapture) {
        int pl = giCaptureArg >> 4, k = giCaptureArg & 15, vk;
        if (bKeyDown(VK_ESCAPE)) {
            giCapture = 0;
            giNavLast = iMenuNavRaw();
            return;
        }
        if (giCapture == 2) {
            int b = iPlatPadAnyButton(pl);
            if (!gbCaptureReleased) {
                gbCaptureReleased = (b < 0 && !(iMenuNavRaw() & 16));
                return;
            }
            if (b >= 0) {
                giPadMap[pl][k] = b;
                giCapture = 0;
                giNavLast = iMenuNavRaw();
            }
            return;
        }
        /* keyboard: wait until nothing is held, then take the first key pressed */
        for (vk = 8; vk < 256; vk++)
            if (bKeyDown(vk) && vk != VK_SHIFT && vk != VK_CONTROL && vk != VK_MENU)
                break;
        if (!gbCaptureReleased) {
            gbCaptureReleased = vk >= 256;
            return;
        }
        if (vk < 256) {
            if (giCapture == 1)
                gcKeyboardControlsSets[pl][k] = (BYTE)vk;
            else
                *(int *)(intptr_t)giCaptureArg = vk;
            giCapture = 0;
            giNavLast = iMenuNavRaw();
        }
        return;
    }

    nav = iMenuNav();
    if (giMenuPage == PG_TEST) {
        /* (every button is being tested: leave with Esc, or with both start buttons together) */
        if ((nav & 32) || (bPlatPadStart(0) && bPlatPadStart(1)) || (bKeyDown(S.iStartKey[0]) && bKeyDown(S.iStartKey[1])))
            vMenuAction(ACT_BACK);
        return;
    }
    if (giMenuPage == PG_MOVES) {
        if (nav & 32) { vMenuAction(ACT_BACK); return; }
        if (nav & 4) { giMoveFighter = (giMoveFighter + NUM_FIGHTER_MOVES - 1) % NUM_FIGHTER_MOVES; giMoveScroll = 0; }
        if (nav & 8) { giMoveFighter = (giMoveFighter + 1) % NUM_FIGHTER_MOVES; giMoveScroll = 0; }
        if (nav & 1) { if (giMoveScroll > 0) giMoveScroll--; }
        if (nav & 2) { giMoveScroll++; }
        return;
    }
    if (giMenuSel >= n)
        giMenuSel = n - 1;
    if (nav & 1)
        giMenuSel = (giMenuSel + n - 1) % n;
    if (nav & 2)
        giMenuSel = (giMenuSel + 1) % n;
    if (nav & 32) {
        vMenuAction(ACT_BACK);
        return;
    }
    it = &a[giMenuSel];
    if (it->iType == MI_VAL && (nav & (4 | 8 | 16))) {
        int v = *it->p;
        if (nav & 4)
            v -= it->iStep;
        else
            v += it->iStep;
        if (v < it->iMin) v = (nav & 16) ? it->iMin : it->iMax;
        if (v > it->iMax) v = it->iMin;
        *it->p = v;
        vApplySettings();
        if (it->p == &S.bWindowed)
            vPlatWindowStyle(ghWnd, !S.bWindowed);
    } else if (nav & 16) {
        switch (it->iType) {
        case MI_PAGE:
            giMenuPage = it->iArg;
            giMenuSel = 0;
            giMenuTop = 0;
            break;
        case MI_ACT:
            vMenuAction(it->iArg);
            break;
        case MI_KEY:
        case MI_PAD:
            giCapture = it->iType == MI_KEY ? 1 : 2;
            giCaptureArg = it->iArg;
            gbCaptureReleased = 0;
            break;
        case MI_SKEY:
            giCapture = 3;
            giCaptureArg = (int)(intptr_t)it->p;
            gbCaptureReleased = 0;
            break;
        }
    }
}

int iArcadeTickFrozen(void)
{
    return gbMenu || gbStageSel || giFatIntro > 0 || giTowerTicks > 0;
}

static void vMenuDraw(void)
{
    MI a[64];
    int n = iPageItems(giMenuPage, a), i, y, rows = 17;
    char szVal[64];

    vFill(0, 0, 640, 480, wColor(0, 0, 3), 0);
    if (giPadWiz) {
        int k;
        sprintf(szVal, "PLAYER %d CONTROLLER SETUP", giPadWiz);
        vText(szVal, -1, 30, 3, 31, 24, 0);
        sprintf(szVal, "%.44s", szPlatPadName(giPadWiz - 1));
        vText(szVal, -1, 70, 1, 20, 20, 20);
        vText("PRESS", -1, 140, 3, 24, 24, 24);
        {
            int iCur = gaiWizOrder[giWizStep < 12 ? giWizStep : 11];
            vText(gaszWizStep[iCur], -1, 172, 5, 31, 31, 0);
            vText(gaszWizHint[iCur], -1, 228, 1, 24, 28, 31);
        }
        for (k = 0; k < giWizStep && k < 12; k++) {
            int iSlot = gaiWizOrder[k];
            sprintf(szVal, "%s: %s", gaszWizStep[iSlot], gaszWiz[iSlot][0] ? gaszWiz[iSlot] : "-");
            vText(szVal, 60 + (k / 6) * 280, 280 + (k % 6) * 22, 1, 20, 28, 20);
        }
        vText("SPACE: SKIP THIS ONE   ESC: CANCEL", -1, 440, 2, 24, 24, 24);
        return;
    }
    vText(gaszPageTitle[giMenuPage], -1, 14, 3, 31, 24, 0);
    vFill(40, 44, 560, 2, wColor(31, 24, 0), 0);

    if (giMenuPage == PG_TEST) {
        static const char *aszB[12] = { "UP", "DOWN", "LEFT", "RIGHT", "KICK", "HP", "TAUNT", "LP", "MP", "DODGE", "START", "COIN" };
        int pl, k;
        for (pl = 0; pl < 2; pl++) {
            int in = 0;
            BYTE *lay = gcKeyboardControlsSets[pl];
            int pad = iPlatPadInput(pl, 1);
            int st[12];
            st[0] = bKeyDown(lay[0]) || (pad & 4);
            st[1] = bKeyDown(lay[2]) || (pad & 8);
            st[2] = bKeyDown(lay[1]) || (pad & 1);
            st[3] = bKeyDown(lay[3]) || (pad & 2);
            for (k = 0; k < 6; k++)
                st[4 + k] = bKeyDown(lay[4 + k]) || (pad & (0x10 << k));
            st[10] = bKeyDown(S.iStartKey[pl]) || bPlatPadStart(pl);
            st[11] = bKeyDown(S.iCoinKey[pl]) || bPlatPadCoin(pl);
            (void)in;
            y = 70 + pl * 170;
            sprintf(szVal, "PLAYER %d", pl + 1);
            vText(szVal, 40, y, 2, 31, 31, 31);
            sprintf(szVal, "PAD: %.40s", szPlatPadName(pl));
            vText(szVal, 40, y + 24, 1, 20, 20, 20);
            {
                char szDbg[120];
                vPlatPadDebug(pl, szDbg, sizeof(szDbg));
                if (szDbg[0])
                    vText(szDbg, 40, y + 34, 1, 14, 24, 14);
            }
            for (k = 0; k < 12; k++) {
                int x = 40 + (k % 6) * 96, yy = y + 46 + (k / 6) * 34;
                vFill(x - 4, yy - 6, 90, 28, st[k] ? wColor(31, 24, 0) : wColor(4, 4, 6), 0);
                vText(aszB[k], x, yy + (strlen(aszB[k]) > 5 ? 4 : 0), strlen(aszB[k]) > 5 ? 1 : 2, st[k] ? 0 : 20, st[k] ? 0 : 20, st[k] ? 0 : 20);
            }
        }
        sprintf(szVal, "CONTROLLERS CONNECTED: %d", iPlatPadCount());
        vText(szVal, -1, 420, 1, 20, 20, 20);
        vText("ESC OR 1P+2P START: BACK", -1, 450, 2, 31, 31, 31);
        return;
    }
    if (giMenuPage == PG_MOVES) {
        const FighterMoves *fm = &gaFighterMoves[giMoveFighter];
        struct { const char *l, *r; int hdr; } lines[32];
        int nl = 0, vis = 16, k;
        vFill(0, 0, 640, 480, wColor(0, 0, 3), 0);
        vText(fm->szTitle, -1, 14, 3, 31, 24, 0);
        vFill(40, 44, 560, 2, wColor(31, 24, 0), 0);
        lines[nl++] = (typeof(lines[0])){ "SPECIAL MOVES", "", 1 };
        for (k = 0; fm->aSpecials[k].szName; k++)
            lines[nl++] = (typeof(lines[0])){ fm->aSpecials[k].szName, fm->aSpecials[k].szInput, 0 };
        lines[nl++] = (typeof(lines[0])){ S.bSupers ? "SUPERS (FULL SUPER BAR)" : "SUPERS", "", 1 };
        lines[nl++] = (typeof(lines[0])){ fm->szSup1Name, S.bSupers ? "D, F, LP+HP" : fm->szSup1Orig, 0 };
        if (fm->szSup2Name)
            lines[nl++] = (typeof(lines[0])){ fm->szSup2Name, S.bSupers ? "D, B, LP+HP" : fm->szSup2Orig, 0 };
        lines[nl++] = (typeof(lines[0])){ S.iFatalityInput ? "FATALITIES (FINISH HIM! - NORMAL)" : "FATALITIES (FINISH HIM! - EASY)", "", 2 };
        lines[nl++] = (typeof(lines[0])){ "FATALITY 1 (FINISHER)", S.iFatalityInput ? fm->szFat1Cmd : "LP / MP", 0 };
        lines[nl++] = (typeof(lines[0])){ fm->szFat2Name, S.iFatalityInput ? fm->szFat2Cmd : "KICK", 0 };
        if (S.bStageFat)
            lines[nl++] = (typeof(lines[0])){ "STAGE FATALITY", S.iFatalityInput ? STAGE_FAT_CMD : "HP (ON STAGE)", 0 };
        lines[nl++] = (typeof(lines[0])){ "BASICS", "", 1 };
        lines[nl++] = (typeof(lines[0])){ "UPPERCUT / LOW KICK", "D+HP  /  D+K", 0 };
        lines[nl++] = (typeof(lines[0])){ "RUN / DODGE / TAUNT", "F, F  /  F  /  C", 0 };
        if (giMoveScroll > nl - vis) giMoveScroll = nl > vis ? nl - vis : 0;
        if (giMoveScroll < 0) giMoveScroll = 0;
        for (k = giMoveScroll; k < nl && k < giMoveScroll + vis; k++) {
            int yy = 54 + (k - giMoveScroll) * 22;
            if (lines[k].hdr == 1) {
                vText(lines[k].l, 40, yy + 2, 2, 31, 24, 0);
            } else if (lines[k].hdr == 2) {
                vText(lines[k].l, 40, yy + 2, 2, 31, 8, 8);
            } else {
                vText(lines[k].l, 52, yy + 2, 1, 28, 28, 28);
                vText(lines[k].r, 600 - iTextWidth(lines[k].r, 2), yy, 2, 31, 31, 14);
            }
        }
        vText("F=FORWARD  B=BACK  D=DOWN  U=UP  LP/MP/HP=PUNCH  K=KICK", -1, 424, 1, 18, 22, 26);
        vText("LEFT/RIGHT: FIGHTER   UP/DOWN: SCROLL   ESC: BACK", -1, 452, 1, 24, 24, 24);
        return;
    }

    if (giMenuSel < giMenuTop)
        giMenuTop = giMenuSel;
    if (giMenuSel >= giMenuTop + rows)
        giMenuTop = giMenuSel - rows + 1;
    for (i = giMenuTop; i < n && i < giMenuTop + rows; i++) {
        MI *it = &a[i];
        int sel = i == giMenuSel;
        y = 58 + (i - giMenuTop) * 22;
        if (sel)
            vFill(24, y - 3, 592, 20, wColor(6, 4, 0), 0);
        vText(it->szLabel, 40, y, 2, sel ? 31 : 22, sel ? 31 : 22, sel ? 31 : 22);
        szVal[0] = 0;
        switch (it->iType) {
        case MI_VAL:
            if (it->aszNames && *it->p >= it->iMin && *it->p <= it->iMax)
                strcpy(szVal, it->aszNames[*it->p]);
            else
                sprintf(szVal, "%d", *it->p);
            break;
        case MI_INFO:
            sprintf(szVal, "%d", *it->p);
            break;
        case MI_KEY: {
            int pl = it->iArg >> 4, k = it->iArg & 15;
            strcpy(szVal, (giCapture == 1 && giCaptureArg == it->iArg) ? "PRESS A KEY" : szKeyName(gcKeyboardControlsSets[pl][k]));
            break;
        }
        case MI_SKEY:
            strcpy(szVal, (giCapture == 3 && giCaptureArg == (int)(intptr_t)it->p) ? "PRESS A KEY" : szKeyName(*it->p));
            break;
        case MI_PAD: {
            int pl = it->iArg >> 4, k = it->iArg & 15;
            strcpy(szVal, (giCapture == 2 && giCaptureArg == it->iArg) ? "PRESS A BUTTON" : szPlatPadButtonName(pl, giPadMap[pl][k]));
            break;
        }
        }
        szVal[24] = 0;
        if (szVal[0])
            vText(szVal, 600 - iTextWidth(szVal, 2), y, 2, 31, sel ? 31 : 24, sel ? 10 : 0);
    }
    if (n > rows) {
        sprintf(szVal, "%d / %d", giMenuSel + 1, n);
        vText(szVal, 600 - iTextWidth(szVal, 1), 440, 1, 16, 16, 16);
    }
    vText(giCapture ? "ESC: CANCEL" : "UP/DOWN: SELECT  LEFT/RIGHT: CHANGE  ESC: BACK", -1, 456, 1, 24, 24, 24);
}

/* ---- the per-tick update (main.c, after vGetPlayerInputs) ------------------------------------- */
void vArcadeTick(void)
{
    kgtEngineObject *pMenu, *pLogos, *pSelect, *pCont, *pBattle;
    int c, bCoin = 0, abStart[2], aiRawNew[2];

    vEnsureInit();
    if (bKeyDown(VK_F12) && !gbPrevF12)
        vSaveScreenshot();
    gbPrevF12 = bKeyDown(VK_F12);
    if (bKeyDown(VK_F9) && !gbPrevF9)
        vDumpDemo();
    gbPrevF9 = bKeyDown(VK_F9);
    if (!S.bEnabled)
        return;
    gdwFrame++;
    vMkTick();
    /* the operator menu */
    if (bKeyDown(S.iServiceKey) && !gbPrevService && !giCapture) {
        if (gbMenu)
            vMenuAction(ACT_SAVE_EXIT);
        else
            vMenuOpen();
    }
    gbPrevService = bKeyDown(S.iServiceKey);
    if (gbMenu) {
        giPhase = PH_MENU;
        vMenuTick();
        return;
    }
    if (giCreditFlash)
        giCreditFlash--;
    if (giChallengeBanner)
        giChallengeBanner--;
    if (giClearBanner && --giClearBanner == 0)
        giClearBonusSide = -1;
    if (giBonusTicks > 0)
        giBonusTicks--;
    /* attract mode sound; play time */
    vApplySound(!S.bAttractSound && (giPhase == PH_ATTRACT || giPhase == PH_DEMO_FIGHT));
    if (giPhase == PH_PLAYING || giPhase == PH_SELECT || giPhase == PH_CONTINUE) {
        if (++gdwPlayTicks >= 60 * TICKS) {
            gdwPlayTicks = 0;
            giBkMinutes++;
        }
    }

    /* coins and start buttons, on the press */
    for (c = 0; c < 2; c++) {
        int bCoinNow = bKeyDown(S.iCoinKey[c]) || bPlatPadCoin(c);
        int bStartNow = bKeyDown(S.iStartKey[c]) || bPlatPadStart(c);
        if (bCoinNow && !gbCoinHeld[c])
            bCoin = 1;
        abStart[c] = (bStartNow && !gbStartHeld[c]) || bQaStart(c);
        gbCoinHeld[c] = bCoinNow;
        gbStartHeld[c] = bStartNow;
        aiRawNew[c] = giRaw[c] & ~giRawLast[c];
        giRawLast[c] = giRaw[c];
    }
    if (bQaOn())
        vQaTick(abStart);
    if (bCoin && !S.bFreePlay) {
        if (++giCoins >= S.iCoinsPerCredit) {
            giCoins = 0;
            if (giCredits < S.iMaxCredits)
                giCredits++;
        }
        giCreditFlash = 60;
        giBkCoins++;
        {
            static kgtWav *pCoin;
            static int bTried, bTried2;
            if (!bTried) {
                bTried = 1;
                WCHAR wsz[MAX_PATH];
                char szUtf8[MAX_PATH * 3];
                MultiByteToWideChar(CP_ACP, 0, S.szCoinSound, -1, wsz, MAX_PATH);
                WideCharToMultiByte(CP_UTF8, 0, wsz, -1, szUtf8, sizeof(szUtf8), NULL, NULL);
                pCoin = kgtwBuildWavFromFileSdl(szUtf8);
            }
            if (!pCoin && !bTried2) {           /* (no coin sound file: one of the game's own, see bMkPlayWav) */
                bTried2 = 1;
                pCoin = pGameFileSound("Ash", ".player", "shotgun_load_shell_2.wav");
                vPlatLog(pCoin ? "coin sound: shotgun_load_shell_2.wav of Ash.player" : "coin sound: the system's FX6.wav");
            }
            if (pCoin)
                vSndPlayWav(pCoin, 0);
            else
                vPlaySysSound("FX6.wav");
        }
    }

    pMenu = pFindObject(MENU_TRAVERSAL);
    pLogos = pFindObject(DISPLAY_TITLE_SCREEN);
    pSelect = pFindObject(CHARACTER_SELECT_SCREEN);
    pCont = pFindObject(GAME_OVER_SCREEN);
    pBattle = pFindObject(BATTLE_STATE);

    /* ---- demo fight running ---- */
    if (gbDemoFight) {
        giPhase = PH_DEMO_FIGHT;
        giDemoTicks++;
        if (!pBattle) {                         /* left some other way */
            vEndDemoFight();
        } else if (bCoin || ((abStart[0] || abStart[1]) && bHasCredit())
                   || giDemoTicks > (S.iDemoFightLength ? S.iDemoFightLength * 30 + (gbFatDemo ? 30 : 0) : 300) * TICKS) {
            gbDemoDone = !bCoin && !abStart[0] && !abStart[1];
            if (!bCoin && (abStart[0] || abStart[1]) && bHasCredit())
                giPendingStart = abStart[0] ? 0 : 1;    /* (started at the title, next tick) */
            vEndDemoFight();
            vHandleStoppingAllWavs(0);
            vGoToAttract(pBattle, 2);
        }
        return;
    }

    /* ---- continue screen ---- */
    if (pCont) {
        if (pCont != gpContinueObj) {
            gpContinueObj = pCont;
            giContinueTicks = S.iContinueSeconds * TICKS + TICKS - 1;
            giGameOverTicks = 0;
        }
        if (giGameOverTicks > 0) {
            giPhase = PH_GAMEOVER;
            if (--giGameOverTicks == 0) {
                gpContinueObj = NULL;
                vScoreRunEnd(giStoryModePlayerIdx & 1);
                vGoToAttract(pCont, 0);
            }
            return;
        }
        giPhase = PH_CONTINUE;
        if (pCont->iProcessStep < 1)
            return;
        /* no YES / NO here: the game places its choice cursor at the yes / no position skills' first
           step parameters every frame; those go off the screen (they serve nothing else) */
        {
            short ash[2];
            int k;
            ash[0] = gkgtKgtSystem.shSkillIdxPositionCursorItDoes;
            ash[1] = gkgtKgtSystem.shSkillIdxPositionCursorItDoesNot;
            for (k = 0; k < 2; k++) {
                kgtSkill *p = &gkgtKgtSystem.kgtCore.pSkillScriptsAlloc[(unsigned short)gkgtKgtSystem.kgtCore.pSkillsAlloc[(unsigned short)ash[k]].shStartingStepIdx];
                p->shParam1 = -200;
                p->shParam2 = -200;
            }
        }
        if (!S.bContinue) {             /* continues switched off: straight to GAME OVER */
            giGameOverTicks = 3 * TICKS;
            giPhase = PH_GAMEOVER;
            return;
        }
        if (gbChallCont) {
            /* after a challenger match: the loser's START is a rematch; when the count runs out the
               winner goes back to the ladder where it was */
            c = giChallWinner ^ 1;
            if (abStart[c] && bHasCredit()) {
                vPlayTauntSound(0);
                giBkContinues++;
                vScoreContinue(c);
                gpContinueObj = NULL;
                vStartChallenge(pCont, 0, 1);
                giPhase = PH_SELECT;
                return;
            }
            if ((aiRawNew[0] | aiRawNew[1]) & IN_BUTTONS)
                giContinueTicks = (giContinueTicks / TICKS) * TICKS - 1;
            if (--giContinueTicks < TICKS) {
                gbChallCont = 0;
                gpContinueObj = NULL;
                vScoreRunEnd(c);
                vResumeLadder(giChallWinner, giLadderChar, giLadderColor, pCont);
                giPhase = PH_PLAYING;
            }
            return;
        }
        c = giStoryModePlayerIdx & 1;
        /* (in story mode slot 0 is the story player's controller) */
        if (abStart[c] && bHasCredit()) {       /* (only START continues; buttons hurry the count) */
            vPlayTauntSound(0);
            vContinue(pCont);
            giPhase = PH_PLAYING;
            return;
        }
        /* a button press skips to the next second */
        if (aiRawNew[0] & IN_BUTTONS)
            giContinueTicks = (giContinueTicks / TICKS) * TICKS - 1;
        if (--giContinueTicks < TICKS) {
            giGameOverTicks = 3 * TICKS;
            giPhase = PH_GAMEOVER;
        }
        return;
    }
    gpContinueObj = NULL;

    /* ---- boot logos ---- */
    if (pLogos && !pMenu) {
        giPhase = PH_BOOT;
        return;
    }

    /* ---- title / opening demo: the attract mode ---- */
    if (pMenu) {
        static int bInfo;
        if (!bInfo) {
            bInfo = 1;
            vWriteInfo();
        }
        giPhase = PH_ATTRACT;
        giTitleStep = pMenu->iProcessStep;
        vTitleTweaks(pMenu);
        if (bKeyDown(VK_F10) && !gbPrevF10 && giProbe == -2) {
            giProbe = -1;
            giProbeWait = 0;
            pMenu->iProcessStep = 2;
        }
        gbPrevF10 = bKeyDown(VK_F10);
        if (giProbe != -2) {
            vProbeTick(pMenu);
            giIdleTicks = 0;
            return;
        }
        /* a high score: the initials first */
        if (pMenu->iProcessStep >= 2 && bEntryTick(aiRawNew, abStart)) {
            giPhase = PH_ENTRY;
            giIdleTicks = 0;
            return;
        }
        if (gbDemoDone) {
            gbDemoDone = 0;
            if (S.bShowHiScores && !bCoin && pMenu->iProcessStep >= 2) {
                giAttractCycle = 2;
                giHiShowTicks = 10 * TICKS;
                giIdleTicks = S.iAttractTitleSeconds * TICKS - giHiShowTicks;
                if (giIdleTicks < 0)
                    giIdleTicks = 0;
            }
        }
        if (bCoin)
            giHiShowTicks = 0;
        else if (giHiShowTicks > 0)
            giHiShowTicks--;
        /* the engine's own title time-out is replaced by ours */
        if (pMenu->iProcessStep == 3 || pMenu->iProcessStep == 5)
            pMenu->pWork015E = (kgtEngineObject *)0x7fffffff;
        /* a coin during the opening demo jumps to the title */
        if (bCoin && pMenu->iProcessStep == 1) {
            pMenu->iProcessStep = 2;
            giIdleTicks = 0;
            return;
        }
        /* start (also a start pressed during the demo fight) */
        if (giPendingStart >= 0) {
            c = giPendingStart;
            giPendingStart = -1;
            if (bHasCredit() && pMenu->iProcessStep >= 2) {
                vStartArcadeLadder(pMenu, c);
                giPhase = PH_SELECT;
                return;
            }
        }
        for (c = 0; c < 2; c++) {
            if ((abStart[c] || (S.bButtonsStart && (aiRawNew[c] & IN_BUTTONS))) && bHasCredit()) {
                vStartArcadeLadder(pMenu, c);
                giPhase = PH_SELECT;
                return;
            }
        }
        /* attract cycle while nobody has put a coin in */
        if (pMenu->iProcessStep >= 2 && !(giCredits > 0)) {
            if (++giIdleTicks > S.iAttractTitleSeconds * TICKS) {
                giIdleTicks = 0;
                giAttractCycle++;
                /* title -> demo fight -> high scores -> title ... */
                if (S.bShowHiScores && (giAttractCycle % 3) == 2) {
                    giHiShowTicks = 10 * TICKS;
                    giIdleTicks = S.iAttractTitleSeconds * TICKS - giHiShowTicks;
                    if (giIdleTicks < 0)
                        giIdleTicks = 0;
                } else if (S.bAttractDemoFights && (giAttractCycle % 3) == 1 && bStartDemoFight(pMenu)) {
                    giPhase = PH_DEMO_FIGHT;
                    return;
                }
                if (0)          /* (no opening movie in the arcade build) */
                    pMenu->iProcessStep = 0;
            }
        } else {
            giIdleTicks = 0;
        }
        return;
    }

    giPhase = pSelect ? PH_SELECT : PH_PLAYING;
    vSelectTick(pSelect);
    if (gbStageSel) {
        vStageSelTick();
        return;
    }

    /* a challenger: the other player pushes start (or a button) during a one-player game */
    if (bInLadder() && !gbChallenge && bHasCredit()) {
        int o = (giStoryModePlayerIdx & 1) ^ 1;
        int bJoin = abStart[o];
        if (!bJoin && S.bButtonsStart) {
            /* in a story fight the engine reads only the ladder player, so read the other one here */
            static int iOtherLast;
            int iOther = pSelect ? giRaw[o] : (iTranslateKeyPress(o, 1) & IN_BUTTONS);
            bJoin = (iOther & ~iOtherLast & IN_BUTTONS) != 0;
            iOtherLast = iOther;
        }
        if (bJoin) {
            kgtEngineObject *pFlow = pFlowObject();
            /* a fight in progress: HERE COMES A NEW CHALLENGER; the select screen or a story scene
               between fights: the other player simply joins (versus select) */
            if (pFlow)
                vStartChallenge(pFlow, pFlow->iJumpIdx == BATTLE_STATE && !pSelect, 0);
        }
    }
}

/* ---- drawing (main.c, just before the frame is shown) ---------------------------------------- */
static WORD wColor(int r, int g, int b)    /* r, g, b 0-31 */
{
    if (giScreenMode)
        return (WORD)((r << 11) | (g << 6) | (g >> 4 << 5) | b);    /* RGB565 */
    return (WORD)((r << 10) | (g << 5) | b);                         /* RGB555 */
}

static void vFill(int x, int y, int w, int h, WORD col, int bHalf)
{
    WORD *p;
    int i, j;
    WORD mask = giScreenMode ? 0x7bef : 0x3def;
    /* (widescreen: a rectangle across the whole game screen covers all the columns in use) */
    if (x <= 0 && x + w >= 640) { x = giClipL; w = giClipR - giClipL; }
    else x += giDrawDX;
    if (x < giClipL) { w -= giClipL - x; x = giClipL; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > giClipR) w = giClipR - x;
    if (y + h > 480) h = 480 - y;
    if (w <= 0 || h <= 0 || !gpFrameBits)
        return;
    for (j = 0; j < h; j++) {
        p = (WORD *)gpFrameBits + (y + j) * giFbW + x;
        for (i = 0; i < w; i++, p++)
            *p = bHalf ? (WORD)(((*p >> 1) & mask) + ((col >> 1) & mask)) : col;
    }
}

static void vGlyph(int ch, int x, int y, int s, WORD col)
{
    const unsigned char *g;
    int r, b;
    if (ch < 0x20 || ch > 0x7e)
        return;
    g = gArcadeFont[ch - 0x20];
    for (r = 0; r < 8; r++)
        for (b = 0; b < 8; b++)
            if (g[r] & (0x80 >> b))
                vFill(x + b * s, y + r * s, s, s, col, 0);
}

/* fonts.c: the game's own digit pictures (hit counter style) for vTextNum; the title font for vTitle */
int iFontDigitW(int d, int s);
void vFontDigit(int d, int x, int y, int s);
int iFontReady(void);
int iFontWidth(const char *sz, int s);
void vFontText(const char *sz, int x, int y, int s, int r, int g, int b);

static int iTextWidth(const char *sz, int s)
{
    return (int)strlen(sz) * 8 * s;
}

/* text with a black drop shadow; x < 0 centres it */
static void vText(const char *sz, int x, int y, int s, int r, int g, int b)
{
    int i, sh = s > 1 ? s / 2 + 1 : 1;
    WORD col = wColor(r, g, b), blk = wColor(0, 0, 0);
    if (x < 0)
        x = (640 - iTextWidth(sz, s)) / 2;
    for (i = 0; sz[i]; i++)
        vGlyph((unsigned char)sz[i], x + i * 8 * s + sh, y + sh, s, blk);
    for (i = 0; sz[i]; i++)
        vGlyph((unsigned char)sz[i], x + i * 8 * s, y, s, col);
}

/* vText, but the digits are the game's own (the red hit counter digits); the letters stay arcade text */
static int iTextNumWidth(const char *sz, int s)
{
    int w = 0, i, d;
    for (i = 0; sz[i]; i++)
        w += (sz[i] >= '0' && sz[i] <= '9' && (d = iFontDigitW(sz[i] - '0', s)) > 0) ? d : 8 * s;
    return w;
}

static void vTextNum(const char *sz, int x, int y, int s, int r, int g, int b)
{
    char c[2] = { 0, 0 };
    int i, d;
    if (x < 0)
        x = (640 - iTextNumWidth(sz, s)) / 2;
    for (i = 0; sz[i]; i++) {
        if (sz[i] >= '0' && sz[i] <= '9' && (d = iFontDigitW(sz[i] - '0', s)) > 0) {
            vFontDigit(sz[i] - '0', x, y, s);
            x += d;
            continue;
        }
        c[0] = sz[i];
        vText(c, x, y, s, r, g, b);
        x += 8 * s;
    }
}

/* a title (FINISH HIM!, GAME OVER ...): the Creepster font, plain with a shadow; the pixel font without it */
static int iTitleWidth(const char *sz, int s)
{
    return iFontReady() > 0 ? iFontWidth(sz, s) : iTextWidth(sz, s);
}

static void vTitle(const char *sz, int x, int y, int s, int r, int g, int b)
{
    if (iFontReady() <= 0) {
        vText(sz, x, y, s, r, g, b);
        return;
    }
    if (x < 0)
        x = (640 - iFontWidth(sz, s)) / 2;
    vFontText(sz, x, y, s, r, g, b);
}

static void vDrawCredits(int y, int iScale)
{
    char sz[32];
    if (!S.bShowCredits)
        return;
    if (S.bFreePlay)
        strcpy(sz, "FREE PLAY");
    else
        sprintf(sz, "CREDIT %d", giCredits);
    if (giCreditFlash && (giCreditFlash / 6) & 1)
        vText(sz, -1, y, iScale, 31, 31, 10);
    else
        vText(sz, -1, y, iScale, 31, 31, 31);
}

/* the side that is not playing the ladder: how to join */
static void vDrawJoinPrompt(void)
{
    const char *sz;
    int o, x;
    if (!bInLadder() || gbChallenge || !((gdwFrame / 50) & 1))
        return;
    o = (giStoryModePlayerIdx & 1) ^ 1;
    sz = bHasCredit() ? (o ? "PUSH 2P START" : "PUSH 1P START") : "INSERT COIN";
    x = o ? 640 - 12 - iTextWidth(sz, 2) : 12;
    vText(sz, x, 436, 2, 31, 24, 0);
}

static void vDrawChallengeBanner(void)
{
    if (!giChallengeBanner)
        return;
    vFill(0, 150, 640, 150, wColor(0, 0, 0), 1);
    if ((giChallengeBanner / 12) & 1) {
        vTitle("HERE COMES A", -1, 172, 4, 31, 31, 31);
        vTitle("NEW CHALLENGER!", -1, 232, 4, 31, 4, 4);
    }
}

static void vArcadeDrawAll(void);

void vArcadeDraw(void)
{
    static int iEvery = -1, iN;
    static DWORD dwNext;
    {   /* (test: TD_SNDTEST - are the game's own stand-in sounds found?) */
        static int n;
        if (++n == 200 && getenv("TD_TEST") && getenv("TD_SNDTEST")) {
            kgtWav *pw = pGameFileSound("Ash", ".player", "shotgun_load_shell_2.wav");
            vPlatLog("SNDTEST coin 'shotgun_load_shell_2.wav' of Ash.player: %s; system FX9.wav %d, FX6.wav %d", pw ? "loaded" : "NOT FOUND",
                     iSysSound("FX9.wav"), iSysSound("FX6.wav"));
            if (pw) vSndPlayWav(pw, 0);
        }
    }
    {   /* (test: TD_WIDECYCLE - another picture shape every 5 seconds, as the operator menu would set it) */
        static int n, iOn = -1;
        static const int aW[] = { 854, 640, 1120, 720, 768 };
        if (iOn < 0) iOn = getenv("TD_TEST") && getenv("TD_WIDECYCLE");
        if (iOn && ++n % 300 == 0) {
            vPlatWideRequest(aW[(n / 300) % 5]);
            vPlatLog("TEST picture width -> %d", aW[(n / 300) % 5]);
        }
    }
    {   /* the game's icon: made once from the TERRORDROME logo of the title screen (a 574x119 picture of
           the demo "Game Select", Game mode.demo), see icon.c.  TD_MAKEICON (set by Install.exe): make it
           and quit - given up after 1500 frames without the logo. */
        static int iDone, iTries;
        kgt_core *pc = &gkgtLoadedDemo.kgtCore;
        if (!iDone) {
            char sz[300];
            int i, iLogo = -1;
            sprintf(sz, "%s%cterrordrome.ico", gszCurrentDirectory, 92);    /* (92: a backslash) */
            if (GetFileAttributesA(sz) != INVALID_FILE_ATTRIBUTES && !getenv("TD_MAKEICON")) {
                iDone = 1;
                vIconUse(FindWindowA("KGT2KGAME", NULL), sz);
            } else {
                if (pc->pImageHeaders)
                    for (i = 0; i < pc->iImagesCount && i < 600 && iLogo < 0; i++)
                        if (pc->pImageHeaders[i].pAlloc && pc->pImageHeaders[i].iWidth >= 540 && pc->pImageHeaders[i].iWidth <= 600
                            && pc->pImageHeaders[i].iHeight >= 100 && pc->pImageHeaders[i].iHeight <= 130)
                            iLogo = i;
                if (iLogo >= 0 && iIconMake(&pc->pImageHeaders[iLogo], (const BYTE *)pc->kgtPalettes, sz)) {
                    iDone = 1;
                    vPlatLog("icon: terrordrome.ico made from the title logo");
                    vIconUse(FindWindowA("KGT2KGAME", NULL), sz);
                } else if (++iTries > 1500) {
                    iDone = 1;
                    vPlatLog("icon: the title logo was not found");
                }
                if (iDone && getenv("TD_MAKEICON"))
                    TerminateProcess(GetCurrentProcess(), GetFileAttributesA(sz) == INVALID_FILE_ATTRIBUTES);
            }
        }
    }
    vArcadeDrawAll();
    /* (test: TD_SHOTEVERY=n - a screenshot every n seconds, font_NNN.bmp) */
    if (iEvery < 0)
        iEvery = getenv("TD_TEST") && getenv("TD_SHOTEVERY") ? atoi(getenv("TD_SHOTEVERY")) : 0;
    if (iEvery > 0 && GetTickCount() >= dwNext && iN < 200) {
        char sz[32];
        if (dwNext) {
            sprintf(sz, "font_%03d.bmp", iN++);
            vSaveScreenshotAs(sz);
        }
        dwNext = GetTickCount() + iEvery * 1000;
    }
}

static void vArcadeDrawAll(void)
{
    if (getenv("TD_TEST") && getenv("TD_STAGESHOT"))
        return;               /* (test: stage previews - nothing on top) */
    char sz[32];
    int bBlink = (gdwFrame / 50) & 1;
    int iSec;

    if (!S.bEnabled || !gbInit || !gpFrameBits)
        return;
    if (giPhase == PH_MENU) {
        vMenuDraw();
        return;
    }
    /* the title video (arcade_art\title.mp4) replaces the title screen's picture */
    if ((giPhase == PH_ATTRACT || giPhase == PH_ENTRY) && giTitleStep >= 2 && S.bTitleVideo && !gbVideoBroken) {
        char szVid[300];
        sprintf(szVid, "%s\\arcade_art\\title.mp4", gszCurrentDirectory);
        if (GetFileAttributesA(szVid) != INVALID_FILE_ATTRIBUTES) {
            if (bVideoDraw(szVid))
                gbVideoOn = 1;
            else
                gbVideoBroken = 1;
        }
    } else if (gbVideoOn) {
        vVideoStop();
        gbVideoOn = 0;
    }

    vMkDraw();
    if (giTowerTicks > 0) {
        vDrawTower();
        return;
    }
    switch (giPhase) {
    case PH_ENTRY:
        vDrawEntry();
        vDrawCredits(452, 2);
        break;

    case PH_BOOT:
    case PH_ATTRACT:
    case PH_DEMO_FIGHT:
        if (giPhase == PH_ATTRACT && giHiShowTicks > 0 && !giClearBanner)
            vDrawHiTable();
        if (giPhase == PH_DEMO_FIGHT)
            vText(gbFatDemo ? "FATALITY DEMONSTRATION" : "DEMO PLAY", -1, 72, 2, 31, gbFatDemo ? 6 : 31, gbFatDemo ? 6 : 31);
        if (bHasCredit()) {
            if (bBlink)
                vText(giCredits > 1 || S.bFreePlay ? "PUSH 1P OR 2P START" : "PUSH START", -1, 400, 3, 31, 24, 0);
        } else if (bBlink) {
            vText("INSERT COIN", -1, 400, 4, 31, 4, 4);
        }
        vDrawCredits(466, 1);
        break;

    case PH_CONTINUE:
        iSec = giContinueTicks / TICKS;
        /* black, the game's "Re-Animate?" (arcade_art: just the words) and the count */
        sprintf(sz, "%d", iSec);
        vTextNum(sz, -1, CONT_NUM_Y, 9, 31, 6, 4);
        if (bHasCredit()) {
            if (bBlink)
                vText(gbChallCont ? ((giChallWinner ^ 1) ? "PUSH 2P START" : "PUSH 1P START") : "PUSH START", -1, 400, 3, 31, 24, 0);
        } else if (bBlink) {
            vText("INSERT COIN", -1, 400, 3, 31, 4, 4);
        }
        vDrawCredits(452, 2);
        break;

    case PH_GAMEOVER:
        vFill(0, 180, 640, 110, wColor(0, 0, 0), 0);
        vTitle("GAME OVER", -1, 205, 6, 31, 4, 4);
        vDrawCredits(452, 2);
        break;

    case PH_SELECT:
        if (gbStageSel) {
            vDrawStageSel();
            break;
        }
        vDrawJoinPrompt();
        if (S.iSelectSeconds && gpSelObj) {
            sprintf(sz, "%d", (giSelTicks + TICKS - 1) / TICKS);
            vTextNum(sz, 628 - iTextNumWidth(sz, 4), 44, 4, 31, 24, 0);
        }
        break;

    case PH_PLAYING:
        vDrawScoreHud();
        vDrawJoinPrompt();
        /* small, out of the way */
        vDrawCredits(466, 1);
        break;
    }
    vDrawChallengeBanner();
    if (giClearBanner && giPhase == PH_ATTRACT) {
        vFill(0, 160, 640, 120, wColor(0, 0, 0), 1);
        vTitle("CONGRATULATIONS!", -1, 186, 4, 31, 24, 0);
        vText("THANK YOU FOR PLAYING", -1, 236, 2, 31, 31, 31);
        if (giClearBonusSide >= 0)
            vText("ALL CLEAR BONUS  100000", -1, 260, 2, 31, 24, 0);
    }
}

/* ================================================================================================
   Scoring and high scores (90s style)
   - points for every hit (by the damage, a combo bonus per extra hit), half for chip damage;
   - round won: time bonus (100 a second), vitality bonus (100 per percent of life), perfect bonus;
   - ladder cleared: all clear bonus;
   - a continue starts the score again from 0 (unless CONTINUE KEEPS SCORE); the run's best counts;
   - when a run ends (game over, ladder cleared, lost to a challenger) a score good enough for the
     table gets the initials entry, on the title screen, before the attract mode goes on;
   - the table (hiscore.ini) is shown in the attract mode between the title and the demo fights.
   ================================================================================================ */
#define HS_COUNT 10
#define PTS_PER_LIFE 20000      /* hit points for a whole life bar */
#define PTS_COMBO 200           /* per hit after the first of a combo */
#define PTS_TIME 100            /* per second left */
#define PTS_VITALITY 100        /* per percent of life left */
#define PTS_PERFECT 20000
#define PTS_ALL_CLEAR 100000

typedef struct HiScore {
    int iScore;
    char szName[4];
    char szChar[32];
} HiScore;

static HiScore gaHi[HS_COUNT];
static int gbHiLoaded;
static int giScore[2], giRunBest[2], gbInRun[2], giRunChar[2] = { -1, -1 };
static int giPend[2], giPendChar[2];                    /* run over: score waiting for the entry */
static int giEntrySide = -1, giEntryRank, giEntryPos, giEntryTicks, giEntryHold, giEntryLast;
static char gszEntry[4];
static int giBonusTicks, giBonusSide, giBonusTime, giBonusVit, giBonusPerfect;
static int giHiShowTicks;                               /* attract: the table is on screen */
static int giClearBonusSide = -1;

static const char gszEntryChars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ.!? ";

static void vHiPath(char *sz)
{
    sprintf(sz, "%s\\hiscore.ini", gszCurrentDirectory);
}

static void vHiDefaults(void)
{
    static const char *aszN[HS_COUNT] = { "FRD", "JSN", "MYR", "CHK", "PIN", "ASH", "CAN", "LTF", "GHO", "TLM" };
    static const char *aszC[HS_COUNT] = { "Freddy Krueger", "Jason Classic", "Michael Myers", "Chucky", "Pinhead",
                                          "Ash", "Candyman", "Leatherface", "Ghostface", "Tall man" };
    int i;
    for (i = 0; i < HS_COUNT; i++) {
        gaHi[i].iScore = (HS_COUNT - i) * 20000;
        strcpy(gaHi[i].szName, aszN[i]);
        strcpy(gaHi[i].szChar, aszC[i]);
    }
}

static void vHiSave(void)
{
    char szFile[300], szKey[16], szVal[96];
    int i;
    vHiPath(szFile);
    for (i = 0; i < HS_COUNT; i++) {
        sprintf(szKey, "Rank%d", i + 1);
        sprintf(szVal, "%d,%s,%s", gaHi[i].iScore, gaHi[i].szName, gaHi[i].szChar);
        WritePrivateProfileStringA("HighScores", szKey, szVal, szFile);
    }
}

static void vHiLoad(void)
{
    char szFile[300], szKey[16], szVal[128];
    int i;
    if (gbHiLoaded)
        return;
    gbHiLoaded = 1;
    vHiDefaults();
    vHiPath(szFile);
    for (i = 0; i < HS_COUNT; i++) {
        char *p, *q;
        sprintf(szKey, "Rank%d", i + 1);
        if (!GetPrivateProfileStringA("HighScores", szKey, "", szVal, sizeof(szVal), szFile))
            continue;
        gaHi[i].iScore = atoi(szVal);
        if (gaHi[i].iScore < 0)
            gaHi[i].iScore = 0;
        if ((p = strchr(szVal, ',')) != NULL) {
            p++;
            q = strchr(p, ',');
            memset(gaHi[i].szName, 0, sizeof(gaHi[i].szName));
            strncpy(gaHi[i].szName, p, q && q - p < 3 ? (size_t)(q - p) : 3);
            gaHi[i].szChar[0] = 0;
            if (q)
                strncpy(gaHi[i].szChar, q + 1, sizeof(gaHi[i].szChar) - 1);
        }
    }
    /* (kept sorted, whatever the file says) */
    for (i = 1; i < HS_COUNT; i++) {
        HiScore h = gaHi[i];
        int j = i - 1;
        while (j >= 0 && gaHi[j].iScore < h.iScore) {
            gaHi[j + 1] = gaHi[j];
            j--;
        }
        gaHi[j + 1] = h;
    }
}

static void vHiReset(void)
{
    vHiDefaults();
    gbHiLoaded = 1;
    vHiSave();
}

static int iHiRank(int iScore)          /* table position the score would take, -1 none */
{
    int i;
    vHiLoad();
    if (iScore <= 0)
        return -1;
    for (i = 0; i < HS_COUNT; i++)
        if (iScore > gaHi[i].iScore)
            return i;
    return -1;
}

/* the controller side that scores for a character slot, -1 none (CPU, demo) */
static int iScoreSide(int iSlot)
{
    if (!S.bEnabled || gbDemoFight || iSlot < 0 || iSlot > 1)
        return -1;
    if (gkgtLoadedCharacter[iSlot].bCpuControlled)
        return -1;
    if (gkgtGameState.kgtGameMode == GAME_MODE_STORY)
        return iSlot == 0 ? (giStoryModePlayerIdx & 1) : -1;
    if (gkgtGameState.kgtGameMode == GAME_MODE_VS_SINGLE)
        return iSlot;
    return -1;
}

static void vAddScore(int iSide, int iPts)
{
    if (iSide < 0 || iPts <= 0)
        return;
    giScore[iSide] += iPts;
    if (giScore[iSide] > 99999990)
        giScore[iSide] = 99999990;
    gbInRun[iSide] = 1;
}

/* battle.c: a hit (or chip damage on a guard) of slot iSlot's attack */
void vArcadeScoreHit(int iSlot, int iTargetSlot, int iDamage, int bGuard, int iCombo)
{
    int iSide = iScoreSide(iSlot), iMax, iPts;
    if (iSide < 0 || iDamage <= 0 || iTargetSlot == iSlot || iTargetSlot < 0 || iTargetSlot > 7)
        return;
    iMax = gkgtLoadedCharacter[iTargetSlot].iLifeMax;
    if (iMax <= 0)
        iMax = 1000;
    iPts = iDamage * PTS_PER_LIFE / iMax;
    if (bGuard)
        iPts /= 2;
    iPts = (iPts + 9) / 10 * 10;
    if (iPts < 10)
        iPts = 10;
    if (!bGuard && iCombo > 1)
        iPts += (iCombo - 1) * PTS_COMBO;
    giRunChar[iSide] = gkgtGameState.iCharSelect[gkgtGameState.kgtGameMode == GAME_MODE_STORY ? 0 : iSlot];
    vAddScore(iSide, iPts);
}

/* engine.c: slot iSlot won the round */
void vArcadeRoundWon(int iSlot)
{
    int iSide = iScoreSide(iSlot);
    kgt_character_struct *c;
    if (iSide < 0)
        return;
    c = &gkgtLoadedCharacter[iSlot];
    giBonusTime = gkgtGameState.iGameTimerInFrames > 0 ? (gkgtGameState.iGameTimerInFrames / TICKS) * PTS_TIME : 0;
    if (giBonusTime > 99 * PTS_TIME)
        giBonusTime = 99 * PTS_TIME;
    giBonusVit = c->iLifeMax > 0 ? (c->iHealth * 100 / c->iLifeMax) * PTS_VITALITY : 0;
    giBonusPerfect = (c->iLifeMax > 0 && c->iHealth >= c->iLifeMax) ? PTS_PERFECT : 0;
    vAddScore(iSide, giBonusTime + giBonusVit + giBonusPerfect);
    giBonusSide = iSide;
    giBonusTicks = 4 * TICKS;
}

static void vScoreRunStart(int iSide)
{
    giScore[iSide] = 0;
    giRunBest[iSide] = 0;
    gbInRun[iSide] = 1;
    giPend[iSide] = 0;
    giRunChar[iSide] = -1;
}

static void vScoreContinue(int iSide)
{
    if (giScore[iSide] > giRunBest[iSide])
        giRunBest[iSide] = giScore[iSide];
    if (!S.bContinueKeepsScore)
        giScore[iSide] = 0;
}

/* the run of a side is over: its best score waits for the initials entry */
static void vScoreRunEnd(int iSide)
{
    int iBest;
    if (iSide < 0 || iSide > 1 || !gbInRun[iSide])
        return;
    gbInRun[iSide] = 0;
    iBest = giScore[iSide] > giRunBest[iSide] ? giScore[iSide] : giRunBest[iSide];
    if (iHiRank(iBest) >= 0 && iBest > giPend[iSide]) {
        giPend[iSide] = iBest;
        giPendChar[iSide] = giRunChar[iSide];
    }
}

static void vScoreLadderCleared(void)
{
    int iSide = giStoryModePlayerIdx & 1;
    if (!gbInRun[iSide])
        return;
    vAddScore(iSide, PTS_ALL_CLEAR);
    giClearBonusSide = iSide;
    vScoreRunEnd(iSide);
}

/* ---- initials entry ---- */
static void vEntryBegin(int iSide)
{
    giEntrySide = iSide;
    giEntryRank = iHiRank(giPend[iSide]);
    giEntryPos = 0;
    strcpy(gszEntry, "A  ");
    giEntryTicks = 30 * TICKS;
    giEntryHold = 0;
    giEntryLast = -1;
}

static void vEntryFinish(void)
{
    int iSide = giEntrySide, r = iHiRank(giPend[iSide]), i;
    if (r >= 0) {
        for (i = HS_COUNT - 1; i > r; i--)
            gaHi[i] = gaHi[i - 1];
        gaHi[r].iScore = giPend[iSide];
        memcpy(gaHi[r].szName, gszEntry, 3);
        gaHi[r].szName[3] = 0;
        for (i = 2; i >= 0 && gaHi[r].szName[i] == ' '; i--)
            gaHi[r].szName[i] = 0;          /* (trailing blanks) */
        if (!gaHi[r].szName[0])
            strcpy(gaHi[r].szName, "???");
        gaHi[r].szChar[0] = 0;
        if (giPendChar[iSide] >= 0 && giPendChar[iSide] < 50)
            strncpy(gaHi[r].szChar, gkgtKgtSystem.szCharacterNames[giPendChar[iSide]], sizeof(gaHi[r].szChar) - 1);
        vHiSave();
    }
    giPend[iSide] = 0;
    giEntrySide = -1;
    giHiShowTicks = 6 * TICKS;              /* show where it went */
}

/* attract mode: run a waiting entry; returns 1 while one is on screen */
static int bEntryTick(const int *aiRawNew, const int *abStart)
{
    int iSide, iIn, iDir = 0, k;
    if (giClearBanner)
        return giEntrySide >= 0;            /* (the congratulations first) */
    if (giEntrySide < 0) {
        for (iSide = 0; iSide < 2; iSide++)
            if (giPend[iSide] > 0 && !gbInRun[iSide]) {
                if (iHiRank(giPend[iSide]) < 0) {
                    giPend[iSide] = 0;
                    continue;
                }
                vEntryBegin(iSide);
                break;
            }
        if (giEntrySide < 0)
            return 0;
    }
    iSide = giEntrySide;
    iIn = giRaw[iSide];
    /* letter up / down (auto repeat while held) */
    if (iIn & (IN_UP | IN_FORWARD))
        iDir = 1;
    else if (iIn & (IN_DOWN | IN_BACK))
        iDir = -1;
    if (iDir && iDir == giEntryLast) {
        if (!(++giEntryHold > 35 && (giEntryHold % 8) == 0))
            iDir = 0;                       /* held: repeat after a moment */
    } else {
        giEntryLast = iDir;
        giEntryHold = 0;
    }
    if (iDir) {
        const char *p = strchr(gszEntryChars, gszEntry[giEntryPos]);
        int n = (int)strlen(gszEntryChars);
        k = p ? (int)(p - gszEntryChars) : 0;
        k = (k + iDir + n) % n;
        gszEntry[giEntryPos] = gszEntryChars[k];
    }
    if (giEntryTicks < 30 * TICKS - 60 && ((aiRawNew[iSide] & IN_BUTTONS) || abStart[iSide])) {
        if (++giEntryPos >= 3) {
            vEntryFinish();
            return 1;
        }
        gszEntry[giEntryPos] = gszEntry[giEntryPos - 1] == ' ' ? 'A' : gszEntry[giEntryPos - 1];
    }
    if (--giEntryTicks <= 0)
        vEntryFinish();
    return 1;
}

/* ---- drawing ---- */
static void vFmtScore(char *sz, int iScore)
{
    sprintf(sz, "%8d", iScore);
}

static const char *szOrdinal(int n)
{
    static char sz[8];
    const char *s = "TH";
    if (n % 100 < 11 || n % 100 > 13) {
        if (n % 10 == 1) s = "ST";
        else if (n % 10 == 2) s = "ND";
        else if (n % 10 == 3) s = "RD";
    }
    sprintf(sz, "%d%s", n, s);
    return sz;
}

static void vUpper(char *d, const char *s, int iMax)
{
    int i;
    for (i = 0; s[i] && i < iMax - 1; i++)
        d[i] = (char)toupper((unsigned char)s[i]);
    d[i] = 0;
}

/* in a fight: 1P score / HI / 2P score under the life bars */
static void vDrawScoreHud(void)
{
    char sz[32], szN[16];
    int iSide;
    if (!S.bEnabled || gbDemoFight || !pFindObject(BATTLE_STATE))
        return;
    vHiLoad();
    for (iSide = 0; iSide < 2; iSide++) {
        if (!gbInRun[iSide])
            continue;
        vFmtScore(szN, giScore[iSide]);
        sprintf(sz, "%dP%s", iSide + 1, szN);
        if (iSide == 0)
            vText(sz, 96, 58, 1, 31, 31, 31);
        else
            vText(sz, 544 - iTextWidth(sz, 1), 58, 1, 31, 31, 31);
    }
    {
        int iHi = gaHi[0].iScore;
        for (iSide = 0; iSide < 2; iSide++)
            if (gbInRun[iSide] && giScore[iSide] > iHi)
                iHi = giScore[iSide];
        vFmtScore(szN, iHi);
        sprintf(sz, "HI%s", szN);
        vText(sz, -1, 58, 1, 31, 20, 0);
    }
    /* round bonus tally */
    if (giBonusTicks > 0) {
        int y = 300;
        vFill(120, y - 10, 400, giBonusPerfect ? 92 : 70, wColor(0, 0, 0), 1);
        sprintf(sz, "TIME      %6d", giBonusTime);
        vText(sz, -1, y, 2, 31, 31, 31);
        sprintf(sz, "VITALITY  %6d", giBonusVit);
        vText(sz, -1, y + 24, 2, 31, 31, 31);
        if (giBonusPerfect) {
            sprintf(sz, "PERFECT   %6d", giBonusPerfect);
            vText(sz, -1, y + 48, 2, 31, 24, 0);
        }
    }
}

/* the table: on the title (attract) or after an entry */
static void vDrawHiTable(void)
{
    char sz[64], szC[32], szN[16];
    int i, y;
    vHiLoad();
    vFill(0, 0, 640, 480, wColor(0, 0, 0), 1);
    vFill(0, 0, 640, 480, wColor(0, 0, 0), 1);
    vFill(0, 0, 640, 480, wColor(0, 0, 0), 1);
    vTitle("HIGH SCORES", -1, 26, 4, 31, 4, 4);
    vText("RANK  SCORE    NAME  FIGHTER", 56, 76, 2, 31, 24, 0);
    for (i = 0, y = 106; i < HS_COUNT; i++, y += 28) {
        int r = 31, g = 31, b = 31;
        if (i == 0) { r = 31; g = 24; b = 0; }
        vFmtScore(szN, gaHi[i].iScore);
        vUpper(szC, gaHi[i].szChar, 15);
        sprintf(sz, "%-4s %s  %-3s   %s", szOrdinal(i + 1), szN, gaHi[i].szName, szC);
        vText(sz, 56, y, 2, r, g, b);
    }
}

static void vDrawEntry(void)
{
    char sz[64], szN[16];
    int i, x, iSide = giEntrySide;
    vFill(0, 0, 640, 480, wColor(0, 0, 0), 1);
    vFill(0, 0, 640, 480, wColor(0, 0, 0), 1);
    vTitle("CONGRATULATIONS!", -1, 40, 3, 31, 24, 0);
    sprintf(sz, "%dP  YOU RANK %s", iSide + 1, szOrdinal(giEntryRank + 1));
    vText(sz, -1, 92, 2, 31, 31, 31);
    vFmtScore(szN, giPend[iSide]);
    sprintf(sz, "SCORE %s", szN);
    vText(sz, -1, 122, 2, 31, 31, 31);
    vTitle("ENTER YOUR INITIALS", -1, 176, 3, 31, 4, 4);
    for (i = 0; i < 3; i++) {
        char c[2] = { gszEntry[i], 0 };
        x = 320 - 3 * 56 / 2 + i * 56;
        if (i > giEntryPos)
            continue;
        if (c[0] == ' ')
            c[0] = '_';
        if (i == giEntryPos && ((gdwFrame / 25) & 1))
            vText(c, x + 4, 236, 6, 31, 24, 0);
        else
            vText(c, x + 4, 236, 6, 31, 31, 31);
        vFill(x, 296, 48, 4, wColor(31, 31, 31), 0);
    }
    vText("UP / DOWN: LETTER    BUTTON: OK", -1, 340, 2, 24, 24, 24);
    sprintf(sz, "%d", giEntryTicks / TICKS);
    vText(sz, -1, 390, 3, 31, 31, 31);
}

/* ================================================================================================
   MK STYLE (FIGHT MECHANICS page, each switchable):
   - IMPACT: big hits (10%+ of a life bar) freeze a little longer and shake the screen; a KO shakes
     hard and flashes;
   - FINISH HIM: the hit that would win the match leaves the loser standing on 1 life, helpless,
     for a few seconds with "FINISH HIM!"; hit him again for the "FATALITY" (else he falls anyway);
   - TOASTY: now and then a big hit pops a jack-o'-lantern in the corner, "TOASTY!"
     (arcade_art\toasty.wav plays if it is there);
   - RUN: double-tap forward and hold to run (walk sped up) on a short run meter.
   ================================================================================================ */
#define MK_SHAKE_BIG 5
#define MK_SHAKE_KO 9
#define MK_FINISH_TICKS ((S.iFatalityInput && S.iFinishSecs < 5 ? 5 : S.iFinishSecs) * TICKS)    /* (UMK3: ~3s Easy, >=5s Normal MK commands) */
#define MK_RUN_MAX 140                  /* ticks of running on a full meter */

static int giShakeTicks, giShakeAmp, giFlashTicks;
static int giFinishSlot = -1, giFinishTicks, giFinishCpuWas, giFinishTimer, gbFinishBypass;
static int giFatalityTicks, giFinishTextTicks;
static int giToastyTicks, gbToastyUsed;
static int giRunMeter[2] = { MK_RUN_MAX, MK_RUN_MAX }, gbRunning[2], giRunLastTap[2], gbRunFwdHeld[2];
static kgtEngineObject *gpMkBattle;     /* the battle the per-match state belongs to */

static void vMkShake(int iAmp, int iTicks)
{
    if (!S.bMkImpact)
        return;
    if (iAmp >= giShakeAmp || giShakeTicks == 0) {
        giShakeAmp = iAmp;
        giShakeTicks = iTicks;
    }
}

/* Plays arcade_art\<szName> if the player put such a file there; returns 1 if it did.  Nothing of the kind
   is shipped: where it is called, one of the original game's own sounds stands in (picked by ear from
   candidates found by measuring all 960 sounds of the game's files):
     FATALITY       the system file's FX9.wav, its low boom
     super          the system file's FX6.wav
     coin           shotgun_load_shell_2.wav of Ash.player (a shell pushed into the shotgun), else FX6.wav
     Ash's fatality his own "swallow this" */
static int bMkPlayWav(const char *szName)
{
    static struct { char sz[40]; kgtWav *pWav; } a[8];
    static int n;
    int i;
    for (i = 0; i < n && strcmp(a[i].sz, szName); i++)
        ;
    if (i == n) {
        char szFile[400], szUtf8[MAX_PATH * 3];
        WCHAR wsz[MAX_PATH];
        if (n == 8)
            return 0;
        n++;
        snprintf(a[i].sz, sizeof(a[i].sz), "%s", szName);
        a[i].pWav = NULL;
        sprintf(szFile, "%s\\arcade_art\\%s", gszCurrentDirectory, szName);
        if (GetFileAttributesA(szFile) != INVALID_FILE_ATTRIBUTES) {
            MultiByteToWideChar(CP_ACP, 0, szFile, -1, wsz, MAX_PATH);
            WideCharToMultiByte(CP_UTF8, 0, wsz, -1, szUtf8, sizeof(szUtf8), NULL, NULL);
            a[i].pWav = kgtwBuildWavFromFileSdl(szUtf8);
        }
    }
    if (a[i].pWav) {
        vSndPlayWav(a[i].pWav, 0);
        return 1;
    }
    return 0;
}

/* a sound of the original game by name, out of one of its data files (szName + szExt in the game folder:
   a fighter's .player, a .stage); NULL if the file or the sound is not there.  For sounds needed while
   their file is not loaded (the coin on the title screen). */
static kgtWav *pGameFileSound(const char *szName, const char *szExt, const char *szSound)
{
    char szFile[400];
    HANDLE h;
    DWORD dwSize, n, o;
    BYTE *p;
    kgtWav *pWav = NULL;
    size_t uLen = strlen(szSound);
    sprintf(szFile, "%s\\%s%s%s", gszCurrentDirectory,
            !_stricmp(szExt, ".player") ? gszSubFighters : (!_stricmp(szExt, ".stage") ? gszSubStages : ""), szName, szExt);
    h = CreateFileA(szFile, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return NULL;
    dwSize = GetFileSize(h, NULL);
    p = dwSize < 0x30000000 ? (BYTE *)malloc(dwSize) : NULL;
    if (p && ReadFile(h, p, dwSize, &n, NULL) && n == dwSize && uLen < 32) {
        /* a sound in the file: its record (0x2a bytes: 4, the name in 32, the size, 2 flag bytes), then the
           RIFF WAVE image */
        for (o = 0x2a; o + 12 <= dwSize; o++) {
            DWORD dwLen;
            void *pCopy;
            if (p[o] != 'R' || memcmp(p + o, "RIFF", 4) != 0 || memcmp(p + o + 8, "WAVE", 4) != 0)
                continue;
            if (_strnicmp((const char *)p + o - 0x26, szSound, uLen) != 0 || p[o - 0x26 + uLen] != 0)
                continue;
            dwLen = *(DWORD *)(p + o + 4) + 8;
            if (dwLen > dwSize - o)
                dwLen = dwSize - o;
            pCopy = GlobalAlloc(GMEM_FIXED, dwLen);
            if (pCopy) {
                memcpy(pCopy, p + o, dwLen);
                pWav = kgtwBuildWav(NULL, pCopy, 1);
                GlobalFree(pCopy);
            }
            break;
        }
    }
    free(p);
    CloseHandle(h);
    return pWav;
}

static void vMkPlayWav(const char *szName)
{
    bMkPlayWav(szName);
}

/* ---- MK blood: extra sprays from the victim's own blood animations ("blood 01" .. "Blood 12",
   "... invert", "Blood Up"; each picks the right colour for its fighter itself) ---- */
static int giBloodSkills[8][24], giBloodCount[8], gbUpperBlood;
static char gszBloodFor[8][64];
static DWORD gadwBloodFrame[64];
static int giBloodRing;

static void vBloodScan(int iSlot)
{
    kgt_character_struct *c = &gkgtLoadedCharacter[iSlot];
    int i;
    /* (keyed by the fighter's name: the next opponent's file can load at the same address) */
    if (strcmp(gszBloodFor[iSlot], c->kgtCore.szName) == 0)
        return;
    snprintf(gszBloodFor[iSlot], sizeof(gszBloodFor[iSlot]), "%s", c->kgtCore.szName);
    giBloodCount[iSlot] = 0;
    for (i = 0; i < c->kgtCore.iActionsCount && giBloodCount[iSlot] < 24; i++) {
        const char *n = c->kgtCore.pSkillsAlloc[i].szName;
        if (_strnicmp(n, "blood ", 6) == 0 && (isdigit((unsigned char)n[6]) || _strnicmp(n + 6, "up", 2) == 0))
            giBloodSkills[iSlot][giBloodCount[iSlot]++] = i;
    }
}

static void vSpawnBlood(int iSlot, int x, int y, int bLeft, int iSkill)
{
    kgtEngineObject *pVictim = gkgtLoadedCharacter[iSlot].pkgtoSelf, *p;
    int iDepth = pVictim->iDepth + 1;
    if (iDepth > 0x7f) iDepth = 0x7f;
    p = kgtoNewEngineObject(READ_SCRIPT, iDepth, x << 16, y << 16);
    if (!p)
        return;
    p->iObjectType = STORY_ENGINE_OBJECT;
    p->iPlayerIdx = iSlot;
    p->iPlayerLookingRight = bLeft;
    p->iLine = pVictim->iLine;
    p->iSkillIdx = iSkill;
    p->iSkillScriptIdx = (WORD)gkgtLoadedCharacter[iSlot].kgtCore.pSkillsAlloc[iSkill].shStartingStepIdx;
    p->iFlags |= 0x40000000;            /* stage coordinates */
}

/* a hit landed: iPct = damage in percent of a life bar */
static void vMkBlood(kgtEngineObject *pAtt, kgtEngineObject *pVic, int x, int y, int iPct)
{
    int iSlot = pVic->iPlayerIdx, n, k, iRecent = 0;
    if (S.iBlood <= 0 || gbDemoFight && S.iBlood < 2 || iSlot < 0 || iSlot > 7)
        return;
    vBloodScan(iSlot);
    if (!giBloodCount[iSlot])
        return;
    /* how much: level 1 a spray, 2 (MK) two or three and a burst on big hits, 3 buckets */
    n = S.iBlood + (iPct >= 6 ? S.iBlood : 0) + (iPct >= 12 ? 2 : 0) + (gbUpperBlood ? 4 : 0) - 1 + rand() % 2;
    gbUpperBlood = 0;
    /* not more than ~40 sprays in flight */
    for (k = 0; k < 64; k++)
        if (gdwFrame - gadwBloodFrame[k] < 60) iRecent++;
    if (n > 40 - iRecent) n = 40 - iRecent;
    for (k = 0; k < n; k++) {
        int bLeft = pAtt ? !(pAtt->iPlayerLookingRight & 1) : rand() % 2;
        /* most fly away from the attacker, some back towards him */
        if (rand() % 4 == 0) bLeft ^= 1;
        {
        int sk = giBloodSkills[iSlot][rand() % giBloodCount[iSlot]];
        if (sk >= gkgtLoadedCharacter[iSlot].kgtCore.iActionsCount
            || _strnicmp(gkgtLoadedCharacter[iSlot].kgtCore.pSkillsAlloc[sk].szName, "blood ", 6) != 0) {
            gszBloodFor[iSlot][0] = 0;      /* (stale: rescan next hit) */
            return;
        }
        vSpawnBlood(iSlot, x + rand() % 21 - 10, y + rand() % 31 - 15, bLeft ? 0 : 1, sk);
    }
        gadwBloodFrame[giBloodRing++ & 63] = gdwFrame;
    }
}

static DWORD gdwBledAt[2];
int iArcadeBloodOwnId(kgtEngineObject *p);
/* the hit sparks on Tall Man ("1 Vertical blade", "8 punch", "14 Saw hitspark" ...: the numbered
   skills of the ATTACKER's file) were drawn red */
static int bTallManSpark(kgtEngineObject *p)
{
    kgt_character_struct *c;
    const char *n;
    if (p->iPlayerIdx < 0 || p->iPlayerIdx > 1)
        return 0;
    c = &gkgtLoadedCharacter[p->iPlayerIdx];
    if (!c->kgtCore.pSkillsAlloc || p->iSkillIdx < 0 || p->iSkillIdx >= c->kgtCore.iActionsCount
        || _strnicmp(gkgtLoadedCharacter[p->iPlayerIdx ^ 1].kgtCore.szName, "tall", 4))
        return 0;               /* (the attacker's file shows them: Tall Man is the one hit) */
    n = c->kgtCore.pSkillsAlloc[p->iSkillIdx].szName;
    return isdigit((unsigned char)n[0]) && strchr(n, ' ') != NULL;
}
/* engine.c, drawing: Tall Man's blood that his files only have in red (puddles, head blood, the sprays
   of the moves without the colour check) is drawn yellow - the red of the palette turned yellow */
void vArcadeTintPalette(kgtEngineObject *p, WORD *pPal, int bRgb565)
{
    int i;
    if (getenv("TD_TEST") && getenv("TD_BLOODLOG") && p && p->iObjectType != PLAYER_ENGINE_OBJECT && iArcadeBloodOwnId(p) != 1 + 8) {
        int nRed = 0, n = 0;
        for (i = 1; i < 256; i++) {
            int w = pPal[i], r, g, b;
            if (!w) continue;
            n++;
            if (bRgb565) { r = w >> 11; g = (w >> 6) & 31; b = w & 31; } else { r = (w >> 10) & 31; g = (w >> 5) & 31; b = w & 31; }
            if (r >= 8 && r * 10 >= g * 20 && r * 10 >= b * 20) nRed++;
        }
        if (n && nRed * 3 > n) {
            static char seen[64][48];
            static int nSeen;
            char key[48];
            const char *nm = "?";
            if (p->iPlayerIdx >= 0 && p->iPlayerIdx < 2 && (p->iObjectType == STORY_ENGINE_OBJECT || p->iObjectType == CHARACTER_ENGINE_OBJECT)
                && gkgtLoadedCharacter[p->iPlayerIdx].kgtCore.pSkillsAlloc && p->iSkillIdx < gkgtLoadedCharacter[p->iPlayerIdx].kgtCore.iActionsCount)
                nm = gkgtLoadedCharacter[p->iPlayerIdx].kgtCore.pSkillsAlloc[p->iSkillIdx].szName;
            snprintf(key, sizeof(key), "%d/%d/%d/%s", p->iObjectType, p->iPlayerIdx, p->iSkillIdx, nm);
            for (i = 0; i < nSeen && strcmp(seen[i], key); i++) ;
            if (i == nSeen && nSeen < 64) {
                strcpy(seen[nSeen++], key);
                vPlatLog("TEST red obj type %d player %d skill %d '%s' bled %u/%u now %u", p->iObjectType, p->iPlayerIdx, p->iSkillIdx, nm, gdwBledAt[0], gdwBledAt[1], gdwFrame);
            }
        }
    }
    if (!S.bEnabled || !p || p->iObjectType == PLAYER_ENGINE_OBJECT)
        return;
    if (iArcadeBloodOwnId(p) != 1 + 8 && !bTallManSpark(p))
        return;
    for (i = 1; i < 256; i++) {
        int w = pPal[i], r, g, b;
        if (!w)
            continue;
        if (bRgb565) { r = w >> 11; g = (w >> 6) & 31; b = w & 31; }
        else { r = (w >> 10) & 31; g = (w >> 5) & 31; b = w & 31; }
        if (r < 4 || r * 10 < g * 16 || r * 10 < b * 16)
            continue;               /* (not a red) */
        g = r * 85 / 100;
        b = b / 3;
        pPal[i] = (WORD)(bRgb565 ? (r << 11) | (g << 6) | b : (r << 10) | (g << 5) | b);
        if (!pPal[i]) pPal[i] = 1;
    }
}

/* battle.c, a COL step: Tall Man's "Grab and Bug" (he holds the victim to his mouth) sprays "Mouth Bug
   Spit" - red blood art the file tints yellow (red + green): the victim's blood, so it stays red */
void vArcadeColFix(kgtEngineObject *p)
{
    kgt_character_struct *c;
    if (!S.bEnabled || !p || p->iPlayerIdx < 0 || p->iPlayerIdx > 1)
        return;
    c = &gkgtLoadedCharacter[p->iPlayerIdx];
    if (!c->kgtCore.pSkillsAlloc || p->iSkillIdx < 0 || p->iSkillIdx >= c->kgtCore.iActionsCount
        || _stricmp(c->kgtCore.pSkillsAlloc[p->iSkillIdx].szName, "Mouth Bug Spit"))
        return;
    p->iColorGreen = 0;
    p->iColorBlue = 0;
}

/* battle.c: an attack connected (not guarded) */
void vArcadeHitFx(kgtEngineObject *pObj, kgtEngineObject *pOther, int iDamage, int iHitX, int iHitY)
{
    int iMax, t;
    if (!S.bEnabled || !pOther || iDamage <= 0 || pOther->iPlayerIdx < 0 || pOther->iPlayerIdx > 7)
        return;
    vUmkHit(pObj, pOther, iDamage, gbUpperBlood);  /* (combo damage, crowd lines; gbUpperBlood: an uppercut) */
    iMax = gkgtLoadedCharacter[pOther->iPlayerIdx].iLifeMax;
    if (pOther->iPlayerIdx < 2)
        gdwBledAt[pOther->iPlayerIdx] = gdwFrame | 1;      /* (whose blood the next sprays are) */
    if (pOther->iObjectType == PLAYER_ENGINE_OBJECT && iMax > 0)
        vMkBlood(pObj, pOther, iHitX, iHitY, iDamage * 100 / iMax);
    if (iMax <= 0 || iDamage * 10 < iMax)
        return;                         /* a big hit: 10% of a life bar or more */
    if (S.bMkImpact) {
        t = 4;
        if (pOther->iOpponentDowntimeInFrames > 0)
            pOther->iOpponentDowntimeInFrames += t;
        if (pObj && pObj->iOpponentDowntimeInFrames > 0)
            pObj->iOpponentDowntimeInFrames += t;
        vMkShake(MK_SHAKE_BIG, 18);
    }
    if (S.bMkToasty && !gbToastyUsed && !gbDemoFight && !giToastyTicks && (rand() % 7) == 0) {
        gbToastyUsed = 1;               /* (once a match at most) */
        giToastyTicks = 110;
        vMkPlayWav("toasty.wav");
    }
}

/* classic MK directional + button fatality sequence buffer (NORMAL mode) */
typedef struct { char cDir; DWORD dwFrame; } FatDir;
static FatDir gaFatSeq[12];
static int gnFatSeq;

/* battle.c (vAddToHealth): the hit would KO pChar; 1 = keep him standing on 1 life ("FINISH HIM") */
int iArcadeFinishIntercept(kgt_character_struct *pChar)
{
    int iSlot = (int)(pChar - &gkgtLoadedCharacter[0]), w;
    if (!S.bEnabled || !S.bMkFinish || gbFinishBypass || (gbDemoFight && !gbFatDemo) || iSlot < 0 || iSlot > 1)
        return 0;
    if (giFinishSlot == iSlot && !giFinishReady)
        return 1;                       /* (still settling into the daze: hits don't count yet) */
    if (giFinishSlot == iSlot) {
        /* the finishing blow */
        giFatalityTicks = 3 * TICKS;
        giFinishTextTicks = 0;
        vPlayCharSound(iSlot, "hurt|pain|scream|aah|ooh", 1);

        vMkShake(MK_SHAKE_KO + 3, 45);
        vMkEndFinish();
        return 0;
    }
    if (giFinishSlot >= 0 || gbFinishDone)
        return 0;                       /* (once a match: the Finisher's later blows are no new FINISH HIM) */
    w = iSlot ^ 1;
    if (gkgtLoadedCharacter[w].iHealth <= 0 || !pChar->pkgtoSelf)
        return 0;
    if (_stricmp(pChar->kgtCore.szName, "zmini") == 0 || _stricmp(gkgtLoadedCharacter[w].kgtCore.szName, "zmini") == 0
        || iFindCmdSkill(&gkgtLoadedCharacter[w], "finisher", NULL) <= 0)
        return 0;                       /* (the zombie bonus fight: no FINISH HIM) */
    if ((gkgtLoadedCharacter[w].iWins + 1 < gkgtGameState.iRoundsAmount
         || gkgtGameState.iCurrentRound < gkgtGameState.iRoundsAmount) && !getenv("TD_FINISH_ANY") && !S.bFatalityMode && !gbFatDemo)
        return 0;                       /* not the deciding round (and never round 1 of a 2-round match) */
    vPlatLog("finish him: round %d of %d, winner %d wins %d, loser %d wins %d", gkgtGameState.iCurrentRound,
        gkgtGameState.iRoundsAmount, w, gkgtLoadedCharacter[w].iWins, iSlot, pChar->iWins);
    giWinnerCpuWas = gkgtLoadedCharacter[w].bCpuControlled;   /* a CPU winner finishes too (MK) */
    gbFinishDone = 1;
    giFinisherReq = 0;
    giFatIntro = 0;
    gbFinisherStarted = 0;
    giFinishSlot = iSlot;
    giFinishTicks = MK_FINISH_TICKS;
    giFinishTimer = gkgtGameState.iGameTimerInFrames;
    giFinishCpuWas = pChar->bCpuControlled;
    pChar->bCpuControlled = 0;          /* (helpless: no CPU, no input) */
    /* MK: first he reels / gets up and stands there dazed; only then "FINISH HIM!" */
    giFinishReady = 0;
    giSettle = giSettleOk = 0;
    giFinishTextTicks = 0;
    gnFatSeq = 0;
    vMkShake(MK_SHAKE_KO, 30);
    if (getenv("TD_TEST"))
        vPlatLog("TEST finish him: loser slot %d, winner cpu %d", iSlot, giWinnerCpuWas);
    return 1;
}

static void vMkEndFinish(void)
{
    if (giFinishSlot >= 0) {
        gkgtLoadedCharacter[giFinishSlot].bCpuControlled = giFinishCpuWas;
        gkgtLoadedCharacter[giFinishSlot ^ 1].bCpuControlled = giWinnerCpuWas;
    }
    giFinishSlot = -1;
    giFinishTicks = 0;
}

static void vPushFatDir(char cDir)
{
    if (gnFatSeq >= 12) {
        memmove(&gaFatSeq[0], &gaFatSeq[1], 11 * sizeof(gaFatSeq[0]));
        gnFatSeq = 11;
    }
    gaFatSeq[gnFatSeq].cDir = cDir;
    gaFatSeq[gnFatSeq].dwFrame = gdwFrame;
    gnFatSeq++;
}

static int bMatchFatCmd(int iNewBtn, const char *szCmd)
{
    char acDirs[8];
    int nDirs = 0, iBtn = 0, i;
    const char *p = szCmd;
    if (!szCmd)
        return 0;
    while (*p) {
        while (*p == ' ' || *p == ',') p++;
        if (!*p) break;
        if (p[0] == 'L' && p[1] == 'P') { iBtn |= 0x80; p += 2; }
        else if (p[0] == 'M' && p[1] == 'P') { iBtn |= 0x100; p += 2; }
        else if (p[0] == 'H' && p[1] == 'P') { iBtn |= 0x20; p += 2; }
        else if (p[0] == 'K') { iBtn |= 0x10; p += 1; }
        else if (p[0] == 'F' || p[0] == 'B' || p[0] == 'D' || p[0] == 'U') {
            if (nDirs < 8) acDirs[nDirs++] = p[0];
            p += 1;
        } else {
            p++;
        }
    }
    if (!iBtn || !(iNewBtn & iBtn) || nDirs <= 0 || gnFatSeq < nDirs)
        return 0;
    if (gdwFrame - gaFatSeq[gnFatSeq - nDirs].dwFrame > 250)
        return 0;
    for (i = 0; i < nDirs; i++)
        if (gaFatSeq[gnFatSeq - nDirs + i].cDir != acDirs[i])
            return 0;
    return 1;
}

/* the input filter: the winner's input during FINISH HIM triggers the Finisher (attack buttons eaten) */
static int iMkFilterFinisher(int iSlot, int iInput)
{
    static int iLast[2];
    int iNew, iNewDir;
    if (giFinishSlot < 0 || iSlot != (giFinishSlot ^ 1) || iSlot < 0 || iSlot > 1)
        return iInput;
    iNewDir = iInput & ~iLast[iSlot] & IN_DIRS;
    iNew = iInput & ~iLast[iSlot] & IN_BUTTONS;
    iLast[iSlot] = iInput;
    if (iNewDir && S.iFatalityInput && !gbFinisherStarted && !giFinisherReq && !giFatIntro) {
        /* in a fight, iInput is already facing-relative (IN_FORWARD = toward opponent, IN_BACK = away) */
        if (iNewDir & IN_FORWARD) vPushFatDir('F');
        if (iNewDir & IN_BACK) vPushFatDir('B');
        if (iNewDir & IN_DOWN) vPushFatDir('D');
        if (iNewDir & IN_UP) vPushFatDir('U');
    }
    if (iNew && !gbFinisherStarted && giFinishReady && !giFinisherReq && !giFatIntro) {
        if (!S.iFatalityInput) {
            giFinisherReq = 1;
            /* EASY (AKI style): kick = custom fatality, punch = original finisher, HP on stage = stage fatality */
            giFinChoice = (iNew & 0x10) && !(iNew & 0x80) ? 2 : 1;
            if ((iNew & 0x20) && !(iNew & 0x90) && iStageFatKind())
                giFinChoice = 3;
        } else {
            /* NORMAL (classic MK directional + button commands) */
            const FighterMoves *fm = pFighterMovesFor(gkgtLoadedCharacter[iSlot].kgtCore.szName);
            if (iStageFatKind() && bMatchFatCmd(iNew, STAGE_FAT_CMD)) {
                giFinisherReq = 1; giFinChoice = 3; gnFatSeq = 0;
            } else if (fm && bMatchFatCmd(iNew, fm->szFat1Cmd)) {
                giFinisherReq = 1; giFinChoice = 1; gnFatSeq = 0;
            } else if (fm && bMatchFatCmd(iNew, fm->szFat2Cmd)) {
                giFinisherReq = 1; giFinChoice = 2; gnFatSeq = 0;
            } else if (!fm) {
                giFinisherReq = 1;
                giFinChoice = (iNew & 0x10) && !(iNew & 0x80) ? 2 : 1;
            }
        }
    }
    return iInput & ~IN_BUTTONS;
}

/* the input filter: a helpless loser does nothing */
static int bMkInputBlocked(int iSlot)
{
    /* the loser all through FINISH HIM; the winner too once his Finisher runs (its CANCEL step would
       let a held direction turn it into a walk) */
    return giFinishSlot >= 0 && (iSlot == giFinishSlot || gbFinisherStarted);
}

/* KO without the finish (the round ended some other way): the shake and flash */
void vArcadeKoFx(void)
{
    if (!S.bEnabled || !S.bMkImpact || giFatalityTicks)
        return;
    giFlashTicks = 8;
    vMkShake(MK_SHAKE_KO, 30);
}


/* FATALITY MODE (operator menu, for testing fatalities): as soon as a fight is under way the
   opponent (the CPU side, or 2P when two play) drops to FINISH HIM - no life, and it is the
   deciding round, so the fatality ends the match */
static void vFatModeTick(kgtEngineObject *pBattle)
{
    static kgtEngineObject *pFor;
    static int iT, iLastTimer, bDone;
    int v, w;
    if (pBattle != pFor) { pFor = pBattle; iT = 0; bDone = 0; iLastTimer = -12345; }
    if (!pBattle || !S.bEnabled || !(gbFatDemo || (S.bFatalityMode && !gbDemoFight)) || !S.bMkFinish || bDone || bBonusFight())
        return;
    if (gkgtGameState.bPaused || iArcadeTickFrozen())
        return;
    if (giFinishSlot >= 0 || gbFinishDone) { bDone = 1; return; }   /* (this match's is done) */
    iT++;
    /* under way: the round clock started running (or, with no clock, a few seconds in) */
    if (!(iLastTimer != -12345 && gkgtGameState.iGameTimerInFrames < iLastTimer && iT > 30) && iT < 450) {
        iLastTimer = gkgtGameState.iGameTimerInFrames;
        return;
    }
    v = (gkgtLoadedCharacter[0].bCpuControlled && !gkgtLoadedCharacter[1].bCpuControlled) ? 0 : 1;
    w = v ^ 1;
    if (!gkgtLoadedCharacter[v].pkgtoSelf || !gkgtLoadedCharacter[w].pkgtoSelf
        || gkgtLoadedCharacter[v].iHealth <= 0 || gkgtLoadedCharacter[w].iHealth <= 0)
        return;
    bDone = 1;
    if (gkgtGameState.iRoundsAmount > 0 && gkgtLoadedCharacter[w].iWins < gkgtGameState.iRoundsAmount - 1)
        gkgtLoadedCharacter[w].iWins = gkgtGameState.iRoundsAmount - 1;   /* (this KO wins the match) */
    vPlatLog("fatality mode: slot %d to FINISH HIM", v);
    vAddToHealth(&gkgtLoadedCharacter[v], -gkgtLoadedCharacter[v].iLifeMax);
}

static void vMkTick(void)
{
    kgtEngineObject *pBattle = pFindObject(BATTLE_STATE);
    int s, dx = 0, dy = 0;

    if (giShakeTicks > 0) {
        int a = S.iShakeStyle == 1 ? (giShakeTicks >= 8 ? giShakeAmp : giShakeAmp * giShakeTicks / 8) : giShakeAmp * giShakeTicks / 18;
        if (a > giShakeAmp) a = giShakeAmp;
        if (a < 1) a = 1;
        if (S.iShakeStyle == 1) {
            /* MK (shake_a11): the world jumps up and down, flipping every 3 ticks */
            dx = 0;
            dy = ((giShakeTicks / 3) & 1) ? a : -a;
        } else {
            dx = (rand() % (2 * a + 1)) - a;
            dy = (rand() % (2 * a + 1)) - a;
        }
        giShakeTicks--;
    }
    vPlatSetShake(dx, dy);
    /* the fatality darkness: behind the fighters, in with the intro, out after FATALITY */
    {
        int iTarget = (giFatIntro > 0 || (gbFinisherStarted && giFinishSlot >= 0) || giFatalityTicks > 0 || giSupFlash > 8) ? FAT_DIM : 0;
        vSuperFlashTick(pBattle != NULL);
        if (!pBattle)
            iTarget = giDimPct = 0;
        if (giDimPct < iTarget) giDimPct = giDimPct + 2 > iTarget ? iTarget : giDimPct + 2;
        else if (giDimPct > iTarget) giDimPct--;
        giDimLayer = -1;
        for (s = 0; s < 2; s++)
            if (gkgtLoadedCharacter[s].pkgtoSelf && (giDimLayer < 0 || gkgtLoadedCharacter[s].pkgtoSelf->iDepth < giDimLayer))
                giDimLayer = gkgtLoadedCharacter[s].pkgtoSelf->iDepth;
        giFrontLayer = -1;
        for (s = 0; s < 2; s++)
            if (gkgtLoadedCharacter[s].pkgtoSelf && gkgtLoadedCharacter[s].pkgtoSelf->iDepth + 2 > giFrontLayer)
                giFrontLayer = gkgtLoadedCharacter[s].pkgtoSelf->iDepth + 2;
        if (giFrontLayer > 0x7f) giFrontLayer = 0x7f;
    }
    vGibTick();
    vHeadlessTick();
    if (!gkgtGameState.bPaused && !iArcadeTickFrozen())
        vBeeTick();
    vUppercutTick();
    vWakeTick();
    vBonusTick(pBattle);
    for (s = 0; s < 2; s++)
        if (gbBodyGone[s] && gkgtLoadedCharacter[s].pkgtoSelf) {
            gkgtLoadedCharacter[s].pkgtoSelf->iColorBlendtype = 4;
            gkgtLoadedCharacter[s].pkgtoSelf->iColorAlpha = 0;
        }
    for (s = 0; s < 2; s++) {
        vUpperSubTick(s);
        vSuperJumpTick(s);
    }
    vFinisherTick();
    vTeleportTick();
    if (giFlashTicks > 0) giFlashTicks--;
    if (giToastyTicks > 0) giToastyTicks--;
    if (giFatalityTicks > 0) giFatalityTicks--;
    if (giFinishTextTicks > 0) giFinishTextTicks--;

    /* per match state */
    if (pBattle != gpMkBattle) {
        vMkEndFinish();
        gpMkBattle = pBattle;
        gbFinishDone = 0;
        giCust = 0;
        giBurnShow = 0;
        giGibN = giChainN = 0;
        giGibBack = giGibFront = -1;
        giSphShow = 0;
        giHeadless = 0;
        giHeadSlot = -1;
        giBees = giBeeOut = giBeeLeave = 0;
        gszFatName = "";
        gpWorm = NULL;
        gbStageFat = 0;
        gbBodyGone[0] = gbBodyGone[1] = 0;
        gbWinHidden[0] = gbWinHidden[1] = 0;
        /* a new match: the "rounds lost" system variables (1 = 1P side, 2 = 2P side, set by each
           fighter's "add lose") start clear.  Left over from the last match they killed the bonus
           fight's zombies as they rose (they die once the 2P side has lost) */
        if (pBattle) {
            gshSysVars[1] = 0;
            gshSysVars[2] = 0;
        }
        gbToastyUsed = 0;
        for (s = 0; s < 2; s++) {
            giRunMeter[s] = MK_RUN_MAX;
            gbRunning[s] = 0;
        }
    }
    vFatModeTick(pBattle);
    vUmkTick(pBattle);
    if (!pBattle) {
        vMkEndFinish();
        return;
    }
    if (gkgtGameState.bPaused || iArcadeTickFrozen())
        return;

    if (getenv("TD_TEST") && getenv("TD_STALE") && !pBattle)
        gshSysVars[2] = 1;              /* (test: a stale "2P lost" from an earlier match) */
    if (getenv("TD_TEST") && bKeyDown(VK_END)) {
        volatile int *p = (volatile int *)(UINT_PTR)0x10;
        *p = 1;                         /* (test: the crash report) */
    }
    /* (test builds: TD_TEST set, F8 / F7 leave player 2 / player 1 one hit from KO) */
    {
        static int iTest = -1;
        if (iTest < 0) iTest = getenv("TD_TEST") != NULL;
        if (iTest && bKeyDown(VK_F8) && gkgtLoadedCharacter[1].iHealth > 3) { vPlatLog("TEST p2 life %d of %d", gkgtLoadedCharacter[1].iHealth, gkgtLoadedCharacter[1].iLifeMax); gkgtLoadedCharacter[1].iHealth = 3; }
        if (iTest && getenv("TD_HIDE_FIGHTERS")) {
            int k;
            for (k = 0; k < 2; k++)
                if (gkgtLoadedCharacter[k].pkgtoSelf) {
                    gkgtLoadedCharacter[k].pkgtoSelf->iColorBlendtype = 4;
                    gkgtLoadedCharacter[k].pkgtoSelf->iColorAlpha = 0;
                }
        }
        if (iTest && bKeyDown(VK_F7) && gkgtLoadedCharacter[0].iHealth > 3) gkgtLoadedCharacter[0].iHealth = 3;
    }
    /* FINISH HIM: the clock stops; time up -> he falls */
    if (giFinishSlot >= 0) {
        kgt_character_struct *c = &gkgtLoadedCharacter[giFinishSlot];
        gkgtGameState.iGameTimerInFrames = giFinishTimer;
        c->bCpuControlled = 0;
        if (c->iHealth <= 0) {
            if (gbFinisherStarted && !giFatalityTicks) {
                giFatalityTicks = 3 * TICKS;    /* the Finisher took him out its own way */
                vMkShake(MK_SHAKE_KO + 3, 45);
            }
            vMkEndFinish();             /* (KO'd some other way) */
        } else if (!giFinishReady) {
            ;                           /* (settling into the daze: the FINISH HIM time hasn't started) */
        } else if (--giFinishTicks <= 0 && gbFinisherStarted) {
            vForceFatality();
        } else if (giFinishTicks <= 0) {
            int iSlot = giFinishSlot;
            vMkEndFinish();
            gbFinishBypass = 1;
            vAddToHealth(&gkgtLoadedCharacter[iSlot], -gkgtLoadedCharacter[iSlot].iLifeMax);
            gbFinishBypass = 0;
            vArcadeKoFx();
        }
    }

    /* RUN: double-tap forward, hold; the walk goes faster while the meter lasts */
    for (s = 0; s < 2; s++) {
        kgt_character_struct *c = &gkgtLoadedCharacter[s];
        kgtEngineObject *o = c->pkgtoSelf;
        int bFwd = (giRaw[s] & IN_FORWARD) != 0;
        if (!S.bMkRun || c->bCpuControlled || !o || gbDemoFight || bMkInputBlocked(s)) {
            gbRunning[s] = 0;
            continue;
        }
        if (bFwd && !gbRunFwdHeld[s]) {
            if (gdwFrame - (DWORD)giRunLastTap[s] < 25 && giRunMeter[s] > 20)
                gbRunning[s] = 1;
            giRunLastTap[s] = (int)gdwFrame;
        }
        gbRunFwdHeld[s] = bFwd;
        if (!bFwd || giRunMeter[s] <= 0)
            gbRunning[s] = 0;
        if (gbRunning[s] && o->iSkillIdx == c->shSkillIdxForward && o->iOpponentDowntimeInFrames <= 0) {
            o->iPosX += (o->iPlayerLookingRight ? -1 : 1) * (int)(1.6 * 65536);
            giRunMeter[s]--;
        } else if (!gbRunning[s] && giRunMeter[s] < MK_RUN_MAX) {
            giRunMeter[s]++;
        }
    }
}

/* the jack-o'-lantern (drawn, no image file) */
static void vDrawPumpkin(int cx, int cy, int r)
{
    int x, y;
    WORD orange = wColor(31, 14, 0), dark = wColor(20, 7, 0), glow = wColor(31, 28, 6), stem = wColor(6, 16, 3);
    vFill(cx - r / 8, cy - r - r / 3, r / 4, r / 2, stem, 0);
    for (y = -r; y <= r; y++)
        for (x = -r * 6 / 5; x <= r * 6 / 5; x++) {
            int ex = x * 5 / 6;
            if (ex * ex + y * y > r * r)
                continue;
            /* ridges */
            WORD c = (abs(x) % (r / 2) < 2) ? dark : orange;
            int px = cx + x, py = cy + y;
            /* eyes: triangles */
            int ey = y + r / 3, lx = x + r / 2, rx = x - r / 2;
            if (ey >= -r / 4 && ey <= 0 && abs(lx) <= (ey + r / 4))
                c = glow;
            if (ey >= -r / 4 && ey <= 0 && abs(rx) <= (ey + r / 4))
                c = glow;
            /* jagged mouth */
            if (y > r / 4 && y < r / 2 + ((abs(x) / 4) % 2 ? 3 : -3) + 2 && abs(x) < r * 2 / 3)
                c = glow;
            vFill(px, py, 1, 1, c, 0);
        }
}

/* engine.c, as the battle interface creates the face pictures: system variable 12 = 1000..1002 is a
   head-taking finisher's "the head is off" mark, and the fighters' face pictures delete themselves
   while it is over 900.  The ladder's own flow clears it between fights; a versus match (or a lost
   fight) that ended in one did not - no faces / icons in the next fight */
void vArcadeBeforeFaces(void)
{
    if (gshSysVars[12] >= 1000 && gshSysVars[12] <= 1002)
        gshSysVars[12] = 0;
}

/* engine.c: system skills the arcade layer replaces (the "trophy" finisher award -> FATALITY) */
int bArcadeHideSystemSkill(int iSkill)
{
    static int iTrophy = -2;
    if (iTrophy == -2) {
        int i;
        iTrophy = -1;
        if (gkgtKgtSystem.kgtCore.pSkillsAlloc)
            for (i = 0; i < gkgtKgtSystem.kgtCore.iActionsCount; i++)
                if (!_stricmp(gkgtKgtSystem.kgtCore.pSkillsAlloc[i].szName, "trophy")) { iTrophy = i; break; }
    }
    if (S.bEnabled && iSkill >= 0 && iSkill == (unsigned short)gkgtKgtSystem.shSkillIdxTitleCursor)
        return 1;
    return S.bEnabled && iSkill >= 0 && iSkill == iTrophy;
}

static void vMkDraw(void)
{
    if (!S.bEnabled)
        return;
    vBonusDraw();
    vUmkDraw();
    if (giFlashTicks > 0) {
        vFill(0, 0, 640, 480, wColor(31, 31, 31), 1);
        if (giFlashTicks > 4)
            vFill(0, 0, 640, 480, wColor(31, 31, 31), 1);
    }
    if (giFinishSlot >= 0 && giFinishReady && giFinishTextTicks > 0 && ((gdwFrame / 8) & 1 || giFinishTextTicks > 150))
        vTitle("FINISH HIM!", -1, 150, 6, 31, 4, 4);
    else if (giFinishSlot >= 0 && giFinishReady && !gbFinisherStarted && !giFatIntro && ((gdwFrame / 12) & 1))
        vTitle("FINISH HIM!", -1, 150, 6, 31, 4, 4);
    if (giFatalityTicks > 0) {
        vTitle("FATALITY", -1, 92, 8, 28, 0, 0);
        if (gszFatName[0])
            vText(gszFatName, -1, 168, 3, 31, 31, 31);
    }
    if (giToastyTicks > 0) {
        /* slides in from the bottom right corner, holds, slides out */
        int t = 110 - giToastyTicks, off;
        if (t < 12) off = (12 - t) * 9;
        else if (giToastyTicks < 12) off = (12 - giToastyTicks) * 9;
        else off = 0;
        vDrawPumpkin(588 + off, 400, 34);
        vText("TOASTY!", 420 + off, 392, 2, 31, 24, 0);
    }
    /* run meters, small, under the scores */
    if (S.bMkRun && gpMkBattle && !gbDemoFight) {
        int s;
        for (s = 0; s < 2; s++) {
            int x, w;
            if (gkgtLoadedCharacter[s].bCpuControlled || giRunMeter[s] >= MK_RUN_MAX)
                continue;
            w = giRunMeter[s] * 60 / MK_RUN_MAX;
            x = s == 0 ? 96 : 544 - 60;
            vFill(x, 70, 60, 3, wColor(6, 6, 6), 0);
            vFill(s == 0 ? x : x + 60 - w, 70, w, 3, wColor(31, 20, 0), 0);
        }
    }
}

/* ---- damage and CPU pace (GAME SETTINGS) ----------------------------------------------------- */
/* battle.c: damage of a hit / chip after the game's corrections; finishers (power 100) unchanged */
int iArcadeScaleDamage(int iDamage, int iPower)
{
    vEnsureInit();
    if (!S.bEnabled || iPower >= 100 || iDamage <= 0 || S.iDamagePct == 100)
        return iDamage;
    iDamage = (iDamage * S.iDamagePct + 50) / 100;
    return iDamage < 1 ? 1 : iDamage;
}

/* battle.c: a CPU attack string is over: frames before the next one */
int iArcadeCpuRest(int iTimer)
{
    int lo, hi, r;
    if (!S.bEnabled || S.iCpuPace == 0 || gbDemoFight)
        return iTimer;
    if (S.iCpuPace == 2) { lo = 70; hi = 140; }
    else { lo = 35; hi = 75; }
    r = lo + rand() % (hi - lo + 1);
    r = r * (10 - S.iDifficulty) / 6;     /* (harder: less rest; difficulty 4 = as listed) */
    return r > iTimer ? r : iTimer;
}

/* battle.c: attacks a CPU may enter in one string, 0 = no limit */
int iArcadeCpuMaxAttacks(void)
{
    if (!S.bEnabled || gbDemoFight)
        return 0;
    return S.iCpuCombo;
}

/* ---- MK uppercut: down + fierce (the characters' "crouch fierce") launches high, lands on the back ---
   The hit takes the "Hit send up +" reaction (every character has it: high, far back, knocked down),
   the launch is made higher still, it does at least 15% damage, freezes and shakes like a big hit. */
#define UPPER_JUNCTION 16       /* system hit junction "Hit send up +" */
static int gbUpperHit;
static int gbUpLanded[2], gbLaunched[2];          /* the hit being processed is an uppercut */
static int giUpperAttacker = -1;
static int giUpperBoost[8];     /* ticks left to boost that slot's launch */
static int gbUpperBoosted[8];

static int bIsUppercut(kgtEngineObject *pObj)
{
    kgt_character_struct *c;
    const char *n;
    if (!pObj || pObj->iObjectType != PLAYER_ENGINE_OBJECT || pObj->iPlayerIdx < 0 || pObj->iPlayerIdx > 7)
        return 0;
    c = &gkgtLoadedCharacter[pObj->iPlayerIdx];
    if (!c->kgtCore.pSkillsAlloc || pObj->iSkillIdx < 0 || pObj->iSkillIdx >= c->kgtCore.iActionsCount)
        return 0;
    n = c->kgtCore.pSkillsAlloc[pObj->iSkillIdx].szName;
    if (pObj->iPlayerIdx < 2 && gbSubActive[pObj->iPlayerIdx] && pObj->iSkillIdx == giSubSkill[pObj->iPlayerIdx])
        return 1;
    return _strnicmp(n, "crouch fierce", 13) == 0;
}

/* battle.c: the hit junction chosen for a hit; an unguarded uppercut takes the big launch */
int iArcadeUppercutJunction(kgtEngineObject *pObj, kgtEngineObject *pOther, int iJunction, int bGuard)
{
    kgt_character_struct *t;
    gbUpperHit = 0;
    if (!S.bEnabled || !S.bMkUppercut || bGuard || !iJunction || !pOther || !bIsUppercut(pObj))
        return iJunction;
    if (pOther->iPlayerIdx < 0 || pOther->iPlayerIdx > 7)
        return iJunction;
    t = &gkgtLoadedCharacter[pOther->iPlayerIdx];
    if (!t->kgtHitJunctions[UPPER_JUNCTION].shAllotmentIdx)
        return iJunction;
    if (pObj->iPlayerIdx >= 0 && pObj->iPlayerIdx < 2)
        gbUpLanded[pObj->iPlayerIdx] = 1;
    if (getenv("TD_TEST")) vPlatLog("TEST upper connect f%u air%d", gdwFrame, pOther->iPosY < pOther->iGroundY - 4 * 65536);  /* (connected: no whiff recovery) */
    /* no re-launching an airborne opponent (no uppercut juggles): an ordinary hit then */
    if (pOther->iPosY < pOther->iGroundY - 4 * 65536)
        return iJunction;
    if (pOther->iPlayerIdx >= 0 && pOther->iPlayerIdx < 2)
        gbLaunched[pOther->iPlayerIdx] = 1;     /* untouchable until he is back up */
    if (getenv("TD_TEST")) vPlatLog("TEST uppercut launch f%u", gdwFrame);
    gbUpperHit = 1;
    giUpperAttacker = pObj->iPlayerIdx;
    giUpperBoost[pOther->iPlayerIdx] = 20;
    gbUpperBoosted[pOther->iPlayerIdx] = 0;
    return UPPER_JUNCTION;
}

/* battle.c: damage of the hit (after the operator scaling) */
int iArcadeUppercutDamage(kgtEngineObject *pOther, int iDamage)
{
    int iMin;
    if (!gbUpperHit || !pOther)
        return iDamage;
    gbUpperHit = 0;
    gbUpperBlood = 1;
    iMin = gkgtLoadedCharacter[pOther->iPlayerIdx].iLifeMax * 15 / 100;
    if (iDamage < iMin)
        iDamage = iMin;
    if (pOther->iOpponentDowntimeInFrames > 0)
        pOther->iOpponentDowntimeInFrames += 8;        /* the MK freeze */
    vMkShake(MK_SHAKE_KO + 2, 34);
    if (giUpperAttacker >= 0)
        vPlayCharSound(giUpperAttacker, "loud_charger|charger_smash|impact punch|impact|smash|punch", 0);
    vPlayCharSound(pOther->iPlayerIdx, "hurt|pain|scream|aah|ooh|ugh|argh", 1);
    return iDamage;
}

/* every tick: the launch of an uppercut victim goes higher - and floats (UMK3: vy -12 with a lighter
   gravity, 0.375 against the jump's 0.5: the same height as before, a longer hang) */
static int giUpperFloat[8], giUpperG[8];

static void vUppercutTick(void)
{
    int i;
    for (i = 0; i < 8; i++) {
        kgtEngineObject *o;
        if (giUpperFloat[i] > 0) {
            o = gkgtLoadedCharacter[i].pkgtoSelf;
            giUpperFloat[i]--;
            if (!o || (o->iPosY >= o->iGroundY && o->iYMomentum >= 0 && giUpperFloat[i] < 290))
                giUpperFloat[i] = 0;    /* (landed) */
            else if (o->iYGravity > 0 && o->iYGravity != giUpperG[i]) {
                giUpperG[i] = o->iYGravity * 3 / 4;
                o->iYGravity = giUpperG[i];
            }
        }
        if (giUpperBoost[i] <= 0)
            continue;
        giUpperBoost[i]--;
        o = gkgtLoadedCharacter[i].pkgtoSelf;
        if (!o || gbUpperBoosted[i])
            continue;
        if (o->iYMomentum < 0 && o->iOpponentDowntimeInFrames <= 0) {
            o->iYMomentum = o->iYMomentum * 116 / 100;  /* (with 3/4 gravity 1.8x the height: the game's own +80%) */
            gbUpperBoosted[i] = 1;
            giUpperFloat[i] = 300;
            giUpperG[i] = 0;
        }
    }
}

/* ================================================================================================
   Character helpers, FINISH HIM with the characters' own Finisher, cancellable taunts, the CPU
   without dodges, Freddy's teleport punch
   ================================================================================================ */
#define giCameraX BSS(int, giCameraX)
void vHandlePlayingSingleSound(kgtSound *pSound);

static kgt_character_struct *pSlotChar(int iSlot)
{
    if (iSlot < 0 || iSlot > 7 || !gkgtLoadedCharacter[iSlot].kgtCore.pSkillsAlloc)
        return NULL;
    return &gkgtLoadedCharacter[iSlot];
}

static int bStartsWithI(const char *s, const char *p)
{
    return _strnicmp(s, p, strlen(p)) == 0;
}

static int iFindSkill(kgt_character_struct *c, const char *szName)
{
    int i;
    for (i = 0; i < c->kgtCore.iActionsCount; i++)
        if (_stricmp(c->kgtCore.pSkillsAlloc[i].szName, szName) == 0)
            return i;
    return -1;
}

/* the standing skill of the first command whose name starts with szPrefix, -1 none */
static int iFindCmdSkill(kgt_character_struct *c, const char *szPrefix, int *piButtons)
{
    int i, k;
    for (i = 0; i < 100; i++) {
        kgtCharacterCommand *m = &c->kgtCommands[i];
        if (!m->szName[0] || !bStartsWithI(m->szName, szPrefix))
            continue;
        if (piButtons) {
            *piButtons = 0;
            for (k = 0; k < 10; k++)
                if (m->shCommandInputs[k] & 0x2000)
                    *piButtons = m->shCommandInputs[k] & IN_BUTTONS;
        }
        if (m->shStandNearCommandSet)
            return m->shStandNearCommandSet;
        if (m->shStandFarCommandSet)
            return m->shStandFarCommandSet;
    }
    return -1;
}

/* the air skill of the first command whose name starts with szPrefix, -1 none */
static int iFindCmdAirSkill(kgt_character_struct *c, const char *szPrefix)
{
    int i;
    for (i = 0; i < 100; i++) {
        kgtCharacterCommand *m = &c->kgtCommands[i];
        if (m->szName[0] && bStartsWithI(m->szName, szPrefix) && m->shAirCommandSet)
            return m->shAirCommandSet;
    }
    return -1;
}

/* plays one of the character's sounds whose name contains one of the |-separated words (a random one:
   not the one played last time, UMK3's sound pools); returns how many matched */
static int iPlayCharSound(int iSlot, const char *szWords, int bRandom)
{
    static int aiLast[8] = { -1, -1, -1, -1, -1, -1, -1, -1 };
    kgt_character_struct *c = pSlotChar(iSlot);
    int i, n = 0, aiHit[32], k;
    char szW[128], szLow[40], *w, *ctx;
    if (!c || !c->kgtCore.pkgtSounds)
        return 0;
    for (i = 0; i < c->kgtCore.iSoundsCount && n < 32; i++) {
        int k, bOk = 0;
        for (k = 0; k < 32 && c->kgtCore.pkgtSounds[i].szName[k]; k++)
            szLow[k] = (char)tolower((unsigned char)c->kgtCore.pkgtSounds[i].szName[k]);
        szLow[k] = 0;
        if (!szLow[0] || strstr(szLow, "none") || strstr(szLow, "win") || strstr(szLow, "i am") || strstr(szLow, "wont"))
            continue;
        strncpy(szW, szWords, sizeof(szW) - 1);
        szW[sizeof(szW) - 1] = 0;
        for (w = strtok_s(szW, "|", &ctx); w; w = strtok_s(NULL, "|", &ctx))
            if (strstr(szLow, w)) { bOk = 1; break; }
        if (bOk)
            aiHit[n++] = i;
    }
    if (!n)
        return 0;
    k = bRandom ? rand() % n : 0;
    if (bRandom && n > 1 && aiHit[k] == aiLast[iSlot & 7])
        k = (k + 1 + rand() % (n - 1)) % n;
    aiLast[iSlot & 7] = aiHit[k];
    vArcadeSndContext(c->pkgtoSelf, &c->kgtCore.pkgtSounds[aiHit[k]]);
    vHandlePlayingSingleSound(&c->kgtCore.pkgtSounds[aiHit[k]]);
    return n;
}

/* first script step of a skill after its leading condition checks (V / goto steps) */
static int iEntryStep(kgt_character_struct *c, int iSkill)
{
    int st = (WORD)c->kgtCore.pSkillsAlloc[iSkill].shStartingStepIdx, k;
    for (k = 1; k < 40; k++) {
        int t = (BYTE)c->kgtCore.pSkillScriptsAlloc[st + k].cSkillType;
        if (t != 0x1f && t != 0x0a)
            return k;
    }
    return 0;
}

/* how far in front of the winner his Finisher's first killing blow lands (the middle of its first
   power-100 attack box), in pixels; 120 when not found */
static int iFinisherReach(kgt_character_struct *c, int iSkill)
{
    int st = (WORD)c->kgtCore.pSkillsAlloc[iSkill].shStartingStepIdx, k;
    for (k = 1; k < 160; k++) {
        const BYTE *b = (const BYTE *)&c->kgtCore.pSkillScriptsAlloc[st + k];
        if (b[0] == 0x00)
            break;                      /* (the next skill) */
        if (b[0] == 0x18 && b[12] > 0) {
            int x = *(const short *)(b + 1), w = *(const short *)(b + 5);
            int d = x + w / 2;
            return d < 40 ? 40 : (d > 260 ? 260 : d);
        }
    }
    return 120;
}

/* ---- FINISH HIM: the loser staggers (his own "Dizzy Finish"), any button of the winner starts the
   winner's own Finisher (its usual conditions skipped), placed next to the loser ---- */
/* the loser drops dead now, with FATALITY */
static void vForceFatality(void)
{
    int iSlot = giFinishSlot;
    if (iSlot < 0)
        return;
    giFatalityTicks = 3 * TICKS;
    vMkShake(MK_SHAKE_KO + 3, 45);
    vMkEndFinish();
    gbFinishBypass = 1;
    vAddToHealth(&gkgtLoadedCharacter[iSlot], -gkgtLoadedCharacter[iSlot].iLifeMax);
    gbFinishBypass = 0;
}

static void vFinisherTick(void)
{
    int v = giFinishSlot, w;
    kgt_character_struct *vc, *wc;
    kgtEngineObject *vo, *wo;
    if (v < 0)
        return;
    w = v ^ 1;
    vc = pSlotChar(v);
    wc = pSlotChar(w);
    if (!vc || !wc || !(vo = vc->pkgtoSelf) || !(wo = wc->pkgtoSelf))
        return;
    {
        static int iLastSk = -1, iLastSt = -1;
        int st = wo->iSkillScriptIdx - (WORD)wc->kgtCore.pSkillsAlloc[wo->iSkillIdx].shStartingStepIdx;
        if (gbFinisherStarted && getenv("TD_TEST") && (wo->iSkillIdx != iLastSk || st < iLastSt))
            vPlatLog("FINSK f%u '%s' st%d (was %d st%d) junc%x dt%d img%d", gdwFrame, wc->kgtCore.pSkillsAlloc[wo->iSkillIdx].szName, st, iLastSk, iLastSt, wo->iHitJunctionIdx, wo->iOpponentDowntimeInFrames, 0);
        iLastSk = wo->iSkillIdx; iLastSt = st;
    }
    if (gbFinisherStarted && getenv("TD_TEST") && (gdwFrame % 5) == 0)
        vPlatLog("FIN f%u W'%s' st%d x%d dt%d | V'%s' x%d hp%d dt%d", gdwFrame,
            wc->kgtCore.pSkillsAlloc[wo->iSkillIdx].szName,
            wo->iSkillScriptIdx - (WORD)wc->kgtCore.pSkillsAlloc[wo->iSkillIdx].shStartingStepIdx, wo->iPosX >> 16,
            wo->iOpponentDowntimeInFrames, vc->kgtCore.pSkillsAlloc[vo->iSkillIdx].szName, vo->iPosX >> 16, vc->iHealth,
            vo->iOpponentDowntimeInFrames);
    /* a CPU winner: no fighting AI now; it does its Finisher after a moment */
    if (giWinnerCpuWas) {
        wc->bCpuControlled = 0;
        if (!gbFinisherStarted && giFinishReady && giFinishTicks < MK_FINISH_TICKS - 140 && !giFatIntro) {
            giFinisherReq = 1;
            giFinChoice = 1 + rand() % (iStageFatKind() ? 3 : 2);
        }
    }
    /* settling: once he is up and in his daze (or after 4 s anyway) and has stood there a moment,
       FINISH HIM starts */
    if (!giFinishReady) {
        int d = iFindSkill(vc, "Dizzy Finish");
        int bUp = vo->iOpponentDowntimeInFrames == 0 && !vo->iHitJunctionIdx && vo->iPosY >= vo->iGroundY - 4 * 65536;
        if (++giSettle > 3 * TICKS && bUp && d > 0 && _stricmp(vc->kgtCore.pSkillsAlloc[vo->iSkillIdx].szName, "Dizzy Finish"))
            vo->iHitJunctionIdx = d;    /* (stuck in something: into the daze now) */
        if (getenv("TD_TEST") && giSettle % 10 == 0)
            vPlatLog("SETTLE d%d sk%d %d V'%s' dt%d junc%x y%d | W'%s' y%d ok%d", d, vo->iSkillIdx, giSettle, vc->kgtCore.pSkillsAlloc[vo->iSkillIdx].szName,
                vo->iOpponentDowntimeInFrames, vo->iHitJunctionIdx, (vo->iGroundY - vo->iPosY) >> 16,
                wc->kgtCore.pSkillsAlloc[wo->iSkillIdx].szName, (wo->iGroundY - wo->iPosY) >> 16, giSettleOk);
        {
            /* (his daze loops through the standing skill now and then) */
            int bDazed = d <= 0 || _stricmp(vc->kgtCore.pSkillsAlloc[vo->iSkillIdx].szName, "Dizzy Finish") == 0
                || vo->iSkillIdx == vc->shSkillIdxStanding;
            if (bDazed && vo->iPosY >= vo->iGroundY - 4 * 65536 && wo->iPosY >= wo->iGroundY - 4 * 65536)
                giSettleOk++;
            else if (!bDazed)
                giSettleOk = 0;
        }
        if (giSettleOk >= 45 || giSettle > 6 * TICKS) {
            giFinishReady = 1;
            giFinishTicks = MK_FINISH_TICKS;
            giFinishTextTicks = 2 * TICKS;
            vMkShake(MK_SHAKE_KO, 20);
            vMkPlayWav("finishhim.wav");
        }
    }
    /* the daze is an action (state 4): as a "free" state the next frame's neutral input would drop
       him to standing and back (a flicker) */
    if (!gbFinisherStarted && _stricmp(vc->kgtCore.pSkillsAlloc[vo->iSkillIdx].szName, "Dizzy Finish") == 0
        && (vo->iStateFlags & 0xc) != 4 && (vo->iStateFlags & 0xc) != 8)
        vo->iStateFlags = (vo->iStateFlags & ~0xc) | 4;
    if (getenv("TD_TEST") && giFinishSlot >= 0 && !gbFinisherStarted)
        vPlatLog("DZ f%u '%s' st%d fl%x", gdwFrame, vc->kgtCore.pSkillsAlloc[vo->iSkillIdx].szName,
            vo->iSkillScriptIdx - (WORD)vc->kgtCore.pSkillsAlloc[vo->iSkillIdx].shStartingStepIdx, vo->iStateFlags);
    if (!gbFinisherStarted && vo->iOpponentDowntimeInFrames == 0 && !vo->iHitJunctionIdx
        && vo->iPosY >= vo->iGroundY - 4 * 65536 && vo->iSkillIdx == vc->shSkillIdxStanding) {
        int d = getenv("TD_NO_DIZZY") ? 0 : iFindSkill(vc, "Dizzy Finish");
        if (d > 0)
            vo->iHitJunctionIdx = d;
    }
    /* MK: the request freezes the fight, the screen darkens and the dread sting plays; then the
       Finisher runs */
    if (giFinisherReq && !gbFinisherStarted && !giFatIntro && wo->iOpponentDowntimeInFrames == 0
        && wo->iPosY >= wo->iGroundY - 4 * 65536) {
        giFinisherReq = 0;
        if (iFindCmdSkill(wc, "finisher", NULL) > 0) {
            giFatIntro = FAT_INTRO_TICKS;
            giFinishTextTicks = 0;
            if (!bMkPlayWav("fatality.wav"))
                vPlaySysSound("FX9.wav");       /* (the game's own low boom) */
        }
    }
    /* the stage fatality: the Leviathan's hooks tear him apart / lightning burns him to the bones */
    if (giFatIntro > 0 && giFatIntro == 1 && giFinChoice == 3) {
        int k = iStageFatKind();
        if (k == 1 && bGibsFor(vc)) {
            giFatIntro = 0;
            gbStageFat = 1;
            vGibStart(30, wc, wo, vc, vo);
            gszFatName = "THE LEVIATHAN";
            vPlayStageSound("clock gong");
        } else if (k == 2 && iBurnSet(vc) >= 0) {
            giFatIntro = 0;
            gbStageFat = 1;
            vBurnStart(wc, wo, vc, vo);
            giBees = 0;
            gszFatName = "STRUCK DOWN";
            giFlashTicks = 14;
            vMkShake(MK_SHAKE_KO + 2, 30);
            vPlayStageSound("thunder");
        } else {
            giFinChoice = 2;            /* (no body parts / skeleton for him: the custom one) */
        }
    }
    if (giFatIntro > 0 && giFatIntro == 1 && giFinChoice == 2 && bCustomFatality(wc)) {
        giFatIntro = 0;
        vCustomStart(wc, wo, vc, vo);
    } else if (giFatIntro > 0 && giFatIntro == 1 && giFinChoice == 2 && iGibFatality(wc) && bGibsFor(vc)) {
        giFatIntro = 0;
        vGibStart(iGibFatality(wc), wc, wo, vc, vo);
    } else if (giFatIntro > 0 && giFatIntro == 1 && giFinChoice == 2 && bMoveFat(wc) && bGibsFor(vc)) {
        giFatIntro = 0;
        vMoveFatGo(wc, wo, vc, vo);
    } else if (giFatIntro > 0 && giFatIntro == 1 && giFinChoice == 2 && iBurnSet(vc) >= 0) {
        giFatIntro = 0;
        vBurnStart(wc, wo, vc, vo);
    }
    if (giFatIntro > 0 && --giFatIntro == 0) {
        int f = iFindCmdSkill(wc, "finisher", NULL);
        if (f > 0) {
            int bLeft = wo->iPosX < vo->iPosX;
            int d = iFinisherReach(wc, f);
            wo->iPosX = vo->iPosX + (bLeft ? -d : d) * 65536;
            wo->iPlayerLookingRight = bLeft ? 0 : 1;
            wc->iFacing = wc->iTargetFacing = wo->iPlayerLookingRight;
            wo->iHitJunctionIdx = (iEntryStep(wc, f) << 16) | f;
            /* the Finishers cost a super stock (their GS step, else they turn into a taunt): FINISH HIM
               gives the winner one */
            if (wc->iSpecialGaugeTokens < 1)
                wc->iSpecialGaugeTokens = 1;
            gbFinisherStarted = 1;
            giFinSkill = f;
            giFinStall = 0;
            wo->iStateFlags = (wo->iStateFlags & ~0x1f) | 4;
            giFinishTicks = 8 * TICKS;
            if (getenv("TD_TEST"))
                vPlatLog("TEST finisher: skill %d step %d reach %d", f, iEntryStep(wc, f), d);     /* (time for the whole Finisher) */
            giFinishTextTicks = 0;
        }
    }
    /* the Finisher is an action (state 4): started through the jump slot it would otherwise count as
       "free" and the next neutral input drops him back to standing */
    if (gbFinisherStarted && !giFatIntro && vc->iHealth > 0 && wo->iSkillIdx == giFinSkill
        && (wo->iStateFlags & 0xc) != 4)
        wo->iStateFlags = (wo->iStateFlags & ~0xc) | 4;
    /* a Finisher that fizzled (the winner back to standing / walking with the loser still up): it
       ends the MK way anyway */
    if (giCust >= 40)
        vMoveFatTick();
    else if (giCust >= 30)
        vChainTick();
    else if (giCust >= 20)
        vSawTick();
    else if (giCust >= 10)
        vBurnTick();
    else if (giCust)
        vCustomTick();
    if (gbFinisherStarted && !giFatIntro && vc->iHealth > 0 && !giCust) {
        int s = wo->iSkillIdx;
        if (s == wc->shSkillIdxStanding || s == wc->shSkillIdxForward || s == wc->shSkillIdxBackward
            || s == wc->shSkillIdxCrouching || s == wc->shSkillIdxMidCrouch)
            giFinStall++;
        else
            giFinStall = 0;
        if (giFinStall > 45)
            vForceFatality();
    }
}

/* ---- taunts: an attack button of the taunting player cuts the taunt short ---- */
static int iMkFilterTaunt(int iSlot, int iInput)
{
    static int iLast[2];
    kgt_character_struct *c;
    kgtEngineObject *o;
    int iNew, iTauntBtn = 0, t;
    if (iSlot < 0 || iSlot > 1)
        return iInput;
    iNew = iInput & ~iLast[iSlot] & IN_BUTTONS;
    iLast[iSlot] = iInput;
    if (!S.bMkTaunt || !iNew || !(c = pSlotChar(iSlot)) || c->bCpuControlled || !(o = c->pkgtoSelf))
        return iInput;
    if (o->iSkillIdx < 0 || o->iSkillIdx >= c->kgtCore.iActionsCount
        || !bStartsWithI(c->kgtCore.pSkillsAlloc[o->iSkillIdx].szName, "taunt"))
        return iInput;
    t = iFindCmdSkill(c, "taunt", &iTauntBtn);
    (void)t;
    if (iNew & ~iTauntBtn)
        o->iHitJunctionIdx = c->shSkillIdxStanding;    /* back to standing; the press is still buffered */
    return iInput;
}

/* ---- Freddy: down, back + punch (or fierce): out through the nearest screen edge, back in from the
   other side behind the opponent with a punch (Scorpion's teleport punch) ---- */
static int giTpTicks[2], giTpDir[2], giTpDownAt[2], giTpBackAt[2], giTpLast[2];

static int bIsFreddy(kgt_character_struct *c)
{
    char sz[64];
    int i;
    for (i = 0; i < 63 && c->kgtCore.szName[i]; i++)
        sz[i] = (char)tolower((unsigned char)c->kgtCore.szName[i]);
    sz[i] = 0;
    return strstr(sz, "freddy") != NULL;
}

static int giTpHold[2], giTpHoldBtn[2];
static int iMkFilterTeleport(int iSlot, int iInput)
{
    kgt_character_struct *c;
    kgtEngineObject *o;
    int iNew;
    if (iSlot < 0 || iSlot > 1)
        return iInput;
    iNew = iInput & ~giTpLast[iSlot];
    giTpLast[iSlot] = iInput;
    if (!S.bMkTeleport || giTpTicks[iSlot] || !(c = pSlotChar(iSlot)) || c->bCpuControlled || !(o = c->pkgtoSelf)
        || !bIsFreddy(c) || giFinishSlot >= 0)
        return iInput;
    if (iNew && getenv("TD_TEST"))
        vPlatLog("TEST tp in slot %d new %#x frame %u skill %d", iSlot, iNew, gdwFrame, o->iSkillIdx);
    if (getenv("TD_TEST") && bKeyDown(VK_HOME)) {       /* (test: the teleport on Home) */
        giTpDownAt[iSlot] = (int)gdwFrame - 2;
        giTpBackAt[iSlot] = (int)gdwFrame - 1;
        iNew |= 0x80;
    }
    if (iNew & IN_DOWN)
        giTpDownAt[iSlot] = (int)gdwFrame;
    /* iInput is already facing-relative in a fight (IN_BACK = away from opponent on both sides) */
    if ((iNew & IN_BACK) && (int)gdwFrame - giTpDownAt[iSlot] < 30)
        giTpBackAt[iSlot] = (int)gdwFrame;
    /* a punch held back a few ticks (the super is ready): the other punch too = the super (both go
       through as a fresh press), else the teleport after all */
    if (giTpHold[iSlot]) {
        if (iInput & ~giTpHoldBtn[iSlot] & 0xa0) {
            giTpHold[iSlot] = 0;
            giTpBackAt[iSlot] = giTpDownAt[iSlot] = -1000;
            return iInput | 0xa0;
        }
        if (--giTpHold[iSlot] > 0)
            return iInput & ~IN_BUTTONS;
        iNew |= giTpHoldBtn[iSlot];             /* (time up: teleport below) */
        giTpHoldBtn[iSlot] = -1;
    }
    /* both punches at once with the bar full: the super (QCB + LP + HP), not the teleport */
    if (giTpHoldBtn[iSlot] == -1 && !(iNew & 0xa0))
        giTpHoldBtn[iSlot] = 0;
    if ((iNew & 0xa0) == 0xa0 && S.bSupers && c->iSpecialGaugeTokens >= 1)
        return iInput;
    /* LP (0x80) or HP (0x20), generous timing, works grounded or mid-jump like Scorpion */
    if ((iNew & 0xa0) && (int)gdwFrame - giTpBackAt[iSlot] < 28 && giTpBackAt[iSlot] >= giTpDownAt[iSlot]
        && o->iOpponentDowntimeInFrames == 0 && !o->iHitJunctionIdx
        && (o->iSkillIdx == c->shSkillIdxStanding || o->iSkillIdx == c->shSkillIdxForward
            || o->iSkillIdx == c->shSkillIdxBackward || o->iSkillIdx == c->shSkillIdxCrouching
            || o->iSkillIdx == c->shSkillIdxMidCrouch || o->iPosY < o->iGroundY - 4 * 65536)) {
        int cx = giCameraX + 320;
        if (S.bSupers && c->iSpecialGaugeTokens >= 1 && !giTpHold[iSlot] && giTpHoldBtn[iSlot] != -1) {
            giTpHold[iSlot] = 5;                /* wait for the other punch */
            giTpHoldBtn[iSlot] = iNew & 0xa0;
            return iInput & ~IN_BUTTONS;
        }
        giTpHoldBtn[iSlot] = 0;
        giTpTicks[iSlot] = 1;
        giTpDir[iSlot] = (o->iPosX >> 16) < cx ? -1 : 1;
        giTpBackAt[iSlot] = giTpDownAt[iSlot] = -1000;
        vPlayCharSound(iSlot, "Teleport", 0);
        return iInput & ~IN_BUTTONS;
    }
    return iInput;
}

static int giTpDbg;
/* Scorpion-style fading motion-blur after-images for Freddy's Teleport Punch (vanish + reappear swoop) */
#define TP_GHOST_MAX 14
typedef struct {
    int iSlot;
    int iPosX, iPosY;
    int iLookRight;
    WORD wImage;
    short shX, shY;
    BYTE cFlags;
    int iLife, iMaxLife;
} TpGhost;
static TpGhost gaTpGhost[TP_GHOST_MAX];
static int giTpGhostNext;
static int giTpPostTrail[2];

static void vTpSpawnGhost(int iSlot, kgt_character_struct *c, kgtEngineObject *o, int iMaxLife, int iDxPx, int bMirror)
{
    const BYTE *st;
    WORD wImg;
    TpGhost *g;
    if (!c || !o || !c->kgtCore.pSkillScriptsAlloc || o->iSkillScriptIdx <= 0)
        return;
    st = (const BYTE *)&c->kgtCore.pSkillScriptsAlloc[o->iSkillScriptIdx - 1];
    if (st[0] != 0x0c)
        return;
    wImg = *(const WORD *)(st + 3);
    if ((wImg & 0x1fff) >= c->kgtCore.iImagesCount)
        return;
    g = &gaTpGhost[giTpGhostNext];
    giTpGhostNext = (giTpGhostNext + 1) % TP_GHOST_MAX;
    g->iSlot = iSlot;
    g->iPosX = o->iPosX + (iDxPx << 16);
    g->iPosY = o->iPosY;
    g->iLookRight = o->iPlayerLookingRight ^ (bMirror ? 1 : 0);
    g->wImage = wImg;
    g->shX = *(const short *)(st + 5);
    g->shY = *(const short *)(st + 7);
    g->cFlags = st[9];
    g->iLife = iMaxLife;
    g->iMaxLife = iMaxLife;
}

static void vTpTrailDraw(void)
{
    static BYTE *pDecBuf;
    static int iDecCap;
    int k;
    if (!gpFrameBits || !gpMkBattle)
        return;
    for (k = 0; k < TP_GHOST_MAX; k++) {
        TpGhost *g = &gaTpGhost[(giTpGhostNext + k) % TP_GHOST_MAX];
        kgt_character_struct *c;
        kgtImageHeader *h;
        DWORD *pal;
        BYTE *pix;
        int w, hh, x0, y0, bFlip, a, x, y;
        WORD *fb = (WORD *)gpFrameBits;
        if (g->iLife <= 0)
            continue;
        c = pSlotChar(g->iSlot);
        if (!c || !c->kgtCore.bLoaded || !c->kgtCore.pImageHeaders)
            continue;
        h = &c->kgtCore.pImageHeaders[g->wImage & 0x1fff];
        if (!h->pAlloc || h->iWidth <= 0 || h->iHeight <= 0)
            continue;
        w = h->iWidth; hh = h->iHeight;
        if (h->iSize) {
            int need = w * hh + ((h->iFlags & 1) ? 0x400 : 0);
            if (need > iDecCap) {
                BYTE *pNew = (BYTE *)realloc(pDecBuf, need);
                if (!pNew) continue;
                pDecBuf = pNew; iDecCap = need;
            }
            iKgtDecompress(pDecBuf, (BYTE *)h->pAlloc, h->iSize);
            if (h->iFlags & 1) { pal = (DWORD *)pDecBuf; pix = pDecBuf + 0x400; }
            else { pal = (DWORD *)c->kgtCore.kgtPalettes + (c->iColor >= 0 ? c->iColor * 0x108 : 0); pix = pDecBuf; }
        } else {
            if (h->iFlags & 1) { pal = (DWORD *)h->pAlloc; pix = (BYTE *)h->pAlloc + 0x400; }
            else { pal = (DWORD *)c->kgtCore.kgtPalettes + (c->iColor >= 0 ? c->iColor * 0x108 : 0); pix = (BYTE *)h->pAlloc; }
        }
        bFlip = (g->wImage & 0x4000) >> 14;
        if (g->iLookRight && !(g->cFlags & 1)) {
            x0 = ((DWORD)w >> 1) - g->shX + (g->iPosX >> 16) - w;
            bFlip ^= 1;
        } else {
            x0 = g->shX - ((DWORD)w >> 1) + (g->iPosX >> 16);
        }
        y0 = g->shY + (g->iPosY >> 16) - hh;
        x0 = x0 - WCAMX + giDrawDX;
        y0 = y0 - BSS(int, giCameraY);
        a = g->iLife * 185 / (g->iMaxLife > 0 ? g->iMaxLife : 1);   /* 0..185 smooth fade */
        for (y = 0; y < hh; y++) {
            int sy = y0 + y;
            BYTE *row;
            if (sy < 0 || sy >= 480) continue;
            row = pix + y * w;
            for (x = 0; x < w; x++) {
                int sx = x0 + x;
                BYTE idx;
                DWORD col;
                int sr, sg, sb, dr, dg, db, r, gg, b;
                WORD d;
                if (sx < giClipL || sx >= giClipR) continue;
                idx = row[bFlip ? (w - 1 - x) : x];
                if (!idx) continue;
                col = pal[idx];
                /* subtle dark-crimson Nightmare tint for Scorpion-style vanishing silhouettes */
                sr = (((col >> 16) & 255) * 105 / 100) >> 3; if (sr > 31) sr = 31;
                sg = (((col >> 8) & 255) * 65 / 100) >> 3;
                sb = ((col & 255) * 65 / 100) >> 3;
                d = fb[sy * giFbW + sx];
                dr = (d >> 10) & 31; dg = (d >> 5) & 31; db = d & 31;
                r = (sr * a + dr * (256 - a)) >> 8;
                gg = (sg * a + dg * (256 - a)) >> 8;
                b = (sb * a + db * (256 - a)) >> 8;
                fb[sy * giFbW + sx] = (WORD)((r << 10) | (gg << 5) | b);
            }
        }
    }
}

static void vTeleportTick(void)
{
    int s, k;
    /* age active ghost after-images */
    if (!gkgtGameState.bPaused && !iArcadeTickFrozen()) {
        for (k = 0; k < TP_GHOST_MAX; k++)
            if (gaTpGhost[k].iLife > 0)
                gaTpGhost[k].iLife--;
        if (!gpMkBattle)
            for (k = 0; k < TP_GHOST_MAX; k++) gaTpGhost[k].iLife = 0;
    }
    if (giTpDbg > 0 && getenv("TD_TEST")) {
        kgt_character_struct *c = pSlotChar(0), *e = pSlotChar(1);
        giTpDbg--;
        if (c && c->pkgtoSelf && e && e->pkgtoSelf)
            vPlatLog("TP f%u x%d y%d look%d tf%d skill'%s' | opp x%d life%d skill'%s'", gdwFrame, c->pkgtoSelf->iPosX >> 16,
                (c->pkgtoSelf->iGroundY - c->pkgtoSelf->iPosY) >> 16, c->pkgtoSelf->iPlayerLookingRight, c->iTargetFacing,
                c->kgtCore.pSkillsAlloc[c->pkgtoSelf->iSkillIdx].szName, e->pkgtoSelf->iPosX >> 16, e->iHealth,
                e->kgtCore.pSkillsAlloc[e->pkgtoSelf->iSkillIdx].szName);
    }
    for (s = 0; s < 2; s++) {
        kgt_character_struct *c = pSlotChar(s), *e;
        kgtEngineObject *o, *eo;
        int t = giTpTicks[s];
        /* post-reappear swoop trail (like Scorpion flying in with his punch) */
        if (giTpPostTrail[s] > 0 && !gkgtGameState.bPaused && !iArcadeTickFrozen()) {
            if (c && (o = c->pkgtoSelf) && gpMkBattle) {
                if ((giTpPostTrail[s] & 1) == 0)
                    vTpSpawnGhost(s, c, o, 14, 0, 0);
            }
            giTpPostTrail[s]--;
        }
        if (!t)
            continue;
        if (!c || !(o = c->pkgtoSelf) || !(e = pSlotChar(s ^ 1)) || !(eo = e->pkgtoSelf) || !gpMkBattle) {
            giTpTicks[s] = 0;
            giTpPostTrail[s] = 0;
            continue;
        }
        if (gkgtGameState.bPaused || iArcadeTickFrozen())
            continue;
        giTpTicks[s]++;
        if (t == 1) {
            /* switch into jumping pose + initial split mirror-image flash as Freddy leaps back */
            vTpSpawnGhost(s, c, o, 18, 0, 0);
            vTpSpawnGhost(s, c, o, 14, -giTpDir[s] * 18, 1);
            if (c->shSkillIdxBackJump > 0)
                o->iHitJunctionIdx = (WORD)c->shSkillIdxBackJump;
            o->iStateFlags = (o->iStateFlags & ~3) | 2;
        }
        if (t == 2)
            vPlayCharSound(s, "FX7", 0);        /* Freddy's original Terrordrome teleport audio cue */
        if (t <= 14) {
            /* out: UMK3 Scorpion backward jump-arc off the screen edge with fading motion ghosts */
            if ((t & 1) == 1)
                vTpSpawnGhost(s, c, o, 16, 0, 0);
            o->iOpponentDowntimeInFrames = 40;
            o->iColorBlendtype = 4;
            o->iColorAlpha = 32 - t * 32 / 14;
            if (o->iColorAlpha < 0) o->iColorAlpha = 0;
            o->iPosX += giTpDir[s] * 22 * 65536;
            o->iPosY -= (15 - t) * 85000;
        } else if (t <= 20) {
            /* brief warp off-screen */
            o->iColorAlpha = 0;
            o->iPosY = o->iGroundY - 600 * 65536;
        } else {
            /* UMK3 Scorpion re-entry: burst in from the opposite side of the screen at jumping height,
               flying horizontally across into the opponent with his air-claw strike + ghost trail */
            int iCamL = giWideFight ? WCAMX - giWideOff : giCameraX;
            int iCamR = iCamL + (giWideFight ? giFbW : 640);
            int x = (eo->iPosX >> 16) - giTpDir[s] * 175, f, toward;
            if (x < iCamL + 32) x = iCamL + 32;
            if (x > iCamR - 32) x = iCamR - 32;
            if (x < 50) x = 50;
            if (x > 1230) x = 1230;
            toward = x > (eo->iPosX >> 16) ? -1 : 1;
            o->iPosX = x * 65536;
            o->iPosY = o->iGroundY - 125 * 65536;
            o->iColorAlpha = 32;
            o->iColorBlendtype = 0;
            o->iXMomentum = toward * 9 * 65536;    /* fast horizontal UMK3 Scorpion flying punch */
            o->iYMomentum = 1 * 65536;
            o->iYGravity = 20000;
            o->iXGravity = 0;
            o->iOpponentDowntimeInFrames = 0;
            o->iPlayerLookingRight = toward < 0 ? 1 : 0;
            c->iFacing = c->iTargetFacing = o->iPlayerLookingRight;
            f = iFindCmdAirSkill(c, "fierce");
            if (f <= 0)
                f = iFindCmdSkill(c, "fierce", NULL);
            o->iHitJunctionIdx = f > 0 ? ((iEntryStep(c, f) << 16) | f) : c->shSkillIdxFalling;
            o->iStateFlags = (o->iStateFlags & ~3) | 2;
            vPlayCharSound(s, "firestart", 0);     /* Freddy's original Terrordrome teleport re-entry cue */
            if ((rand() % 3) == 0)
                vPlayCharSound(s, "travelling", 0);
            giTpPostTrail[s] = 18;
            giTpTicks[s] = 0;
            giTpDbg = 40;
        }
    }
}


/* ---- supers, Marvel vs Capcom style: ONE bar; full = QCF + LP + HP (first super) or QCB + LP + HP
   (second); the old Finisher command is gone from the fights (FINISH HIM does the fatalities) ---- */
#define SUP_MAXCH 24
static struct { char szName[32]; short aIn[100][10]; short aTime[100]; char aKind[100]; } gaSupBak[SUP_MAXCH];
static int giSupPrevTok[2];
static int gbSupSpent[2];

/* battle.c: a move spent a super stock (its gauge step) */
void vArcadeSuperSpent(int iPlayerIdx)
{
    if (iPlayerIdx >= 0 && iPlayerIdx < 2)
        gbSupSpent[iPlayerIdx] = 1;
}

/* does skill iSkill (or what it jumps to first) use the special stock (a GS step)? */
static int bSkillUsesStock(kgt_character_struct *c, int iSkill, int iDepth)
{
    int st, k, n = c->kgtCore.iActionsCount;
    if (iSkill <= 0 || iSkill >= n)
        return 0;
    st = (WORD)c->kgtCore.pSkillsAlloc[iSkill].shStartingStepIdx;
    for (k = 0; k < 80; k++) {
        BYTE *b = (BYTE *)&c->kgtCore.pSkillScriptsAlloc[st + k];
        int t = b[0];
        if (k && t == 0)
            break;                          /* the next skill's START */
        if (t == 0x10)
            return 1;
        if (iDepth < 3 && (t == 0x0a || t == 0x0b || t == 0x02 || t == 0x16)) {
            int w = t == 0x0a || t == 0x0b ? *(WORD *)(b + 1) : *(WORD *)(b + 2);
            if (w != iSkill && bSkillUsesStock(c, w, iDepth + 1))
                return 1;
        }
    }
    return 0;
}

/* 0 a normal command, 1 the Finisher, 2 first super (QCF), 3 second super (QCB) - by the loaded
   character's (cached) command list */
static int iSupSlot(kgt_character_struct *c)
{
    int i, iFree = -1;
    for (i = 0; i < SUP_MAXCH; i++) {
        if (gaSupBak[i].szName[0] && strcmp(gaSupBak[i].szName, c->kgtCore.szName) == 0)
            return i;
        if (!gaSupBak[i].szName[0] && iFree < 0)
            iFree = i;
    }
    return iFree < 0 ? 0 : iFree;
}

static int iSuperKind(kgt_character_struct *c, int iCmd)
{
    int k = iSupSlot(c);
    if (iCmd < 0 || iCmd >= 100 || strcmp(gaSupBak[k].szName, c->kgtCore.szName))
        return 0;
    return gaSupBak[k].aKind[iCmd];
}

/* battle.c, every fighter at the start of a round: one bar at most, the inputs rewritten (the file's own
   inputs are kept and put back when the option is off) */
void vArcadeOwnerInit(kgt_character_struct *c)
{
    int k = iSupSlot(c), i, n1 = 0, iFirst = -1, aiSup[100], nSup = 0;
    if (strcmp(gaSupBak[k].szName, c->kgtCore.szName)) {
        /* first time: back up the inputs, find the Finisher and the supers */
        memset(&gaSupBak[k], 0, sizeof(gaSupBak[k]));
        strncpy(gaSupBak[k].szName, c->kgtCore.szName, 31);
        for (i = 0; i < 100; i++) {
            kgtCharacterCommand *m = &c->kgtCommands[i];
            memcpy(gaSupBak[k].aIn[i], m->shCommandInputs, sizeof(m->shCommandInputs));
            gaSupBak[k].aTime[i] = m->shCommandTime;
            if (!m->szName[0] || !m->shCommandTime)
                continue;
            if (bStartsWithI(m->szName, "finisher")) {
                gaSupBak[k].aKind[i] = 1;
                continue;
            }
            if (bSkillUsesStock(c, m->shStandNearCommandSet, 0) || bSkillUsesStock(c, m->shStandFarCommandSet, 0)
                || bSkillUsesStock(c, m->shAirCommandSet, 0) || bSkillUsesStock(c, m->shCrouchedCommandSet, 0))
                aiSup[nSup++] = i;
        }
        /* a name with a 2 in it is the second super; otherwise in list order */
        for (i = 0; i < nSup && iFirst < 0; i++)
            if (!strchr(c->kgtCommands[aiSup[i]].szName, '2'))
                iFirst = aiSup[i];
        if (iFirst < 0 && nSup)
            iFirst = aiSup[0];
        for (i = 0; i < nSup; i++) {
            if (aiSup[i] == iFirst)
                gaSupBak[k].aKind[aiSup[i]] = 2;
            else if (!n1++)
                gaSupBak[k].aKind[aiSup[i]] = 3;
            /* (a third one keeps its own input) */
        }
        if (getenv("TD_TEST"))
            for (i = 0; i < 100; i++)
                if (gaSupBak[k].aKind[i])
                    vPlatLog("TEST super %s: '%s' kind %d", c->kgtCore.szName, c->kgtCommands[i].szName, gaSupBak[k].aKind[i]);
    }
    for (i = 0; i < 100; i++) {
        short *in = c->kgtCommands[i].shCommandInputs;
        int kind = gaSupBak[k].aKind[i];
        memcpy(in, gaSupBak[k].aIn[i], sizeof(gaSupBak[k].aIn[i]));
        if (gaSupBak[k].aTime[i])
            c->kgtCommands[i].shCommandTime = gaSupBak[k].aTime[i];
        if (!S.bEnabled || !S.bSupers || kind < 2)
            continue;
        c->kgtCommands[i].shCommandTime = 26;       /* (a quarter circle with time to spare; no buffer clear) */
        /* down, forward (back), then light punch + heavy punch together (any direction) */
        in[0] = 0x3004;
        in[1] = kind == 2 ? 0x3002 : 0x3006;
        in[2] = 0x2000 | 0x80 | 0x20;
        in[3] = in[4] = in[5] = in[6] = in[7] = in[8] = 0x1000;
        in[9] = 0;
    }
    if (S.bEnabled && S.bSupers) {
        c->iStockMax = 1;
        if (getenv("TD_TEST") && getenv("TD_FULLBAR"))
            c->iSpecialGaugeTokens = 1;
        if (getenv("TD_TEST"))
            vPlatLog("TEST owner init p%d %s tok %d", (int)(c - gkgtLoadedCharacter) + 1, c->kgtCore.szName, c->iSpecialGaugeTokens);
        if (c->iSpecialGaugeTokens > 1)
            c->iSpecialGaugeTokens = 1;
    }
    if (getenv("TD_TEST") && 0)
        vPlatLog("TEST gauge %s: stockmax %d size %d start %d +atk %d +hit %d", c->kgtCore.szName, c->iSpecialStockMax,
                 c->iSpecialGaugeMax, c->cStartingStock, c->shSpecialGaugeIncreaseOnAttack, c->shSpecialGaugeIncreaseOnHit);
}

/* battle.c command matching: the Finisher only through FINISH HIM, a super only with the full bar */
int iArcadeSkipCommand(int iPlayer, int iCmd)
{
    kgt_character_struct *c;
    int kind;
    if (!S.bEnabled || iPlayer < 0 || iPlayer > 1)
        return 0;
    c = &gkgtLoadedCharacter[iPlayer];
    /* replace Freddy's original Terrordrome teleport with the Scorpion-style Teleport Punch */
    if (S.bMkTeleport && bIsFreddy(c) && iCmd >= 0 && iCmd < 100
        && _stricmp(c->kgtCommands[iCmd].szName, "teleport") == 0)
        return 1;
    if (!S.bSupers)
        return 0;
    kind = iSuperKind(c, iCmd);
    if (kind == 1)
        return 1;
    if (kind >= 2 && c->iSpecialGaugeTokens < 1)
        return 1;
    return 0;
}

/* battle.c: with the MvC bar the gauge fills by the damage done / taken, so it keeps up with the
   operator's DAMAGE setting: dealing SUP_FILL_ATK percent of a life bar fills it, taking SUP_FILL_HIT
   percent fills it (a fight is shorter with more damage, the bar comes just as often per round) */
#define SUP_FILL_ATK 40
#define SUP_FILL_HIT 55
int iArcadeOwnGauge(void)
{
    return S.bEnabled && S.bSupers;
}

void vArcadeGaugeHit(int iAttacker, int iVictim, int iDamage)
{
    static int aiFrac[8];
    int k, p, iFill;
    if (!iArcadeOwnGauge() || iDamage <= 0 || giFinishSlot >= 0)
        return;
    for (k = 0; k < 2; k++) {
        p = (k ? iVictim : iAttacker) & 7;
        if (p > 1 || !gkgtLoadedCharacter[iVictim & 7].iLifeMax)
            continue;
        iFill = k ? SUP_FILL_HIT : SUP_FILL_ATK;
        /* gauge units (iSpecialMax for a full bar) per damage, with the remainder kept */
        aiFrac[p] += iDamage * gkgtLoadedCharacter[p].iSpecialMax * 100;
        {
            int den = gkgtLoadedCharacter[iVictim & 7].iLifeMax * iFill, add = aiFrac[p] / den;
            aiFrac[p] -= add * den;
            if (add > 0)
                vAddToSpecialGauge(p, add);
        }
    }
}

/* engine.c: the bar drawn full while the super is ready (the engine keeps the gauge at 0 then) */
int iArcadeGaugeShown(int iPlayer)
{
    kgt_character_struct *c = &gkgtLoadedCharacter[iPlayer & 7];
    if (S.bEnabled && S.bSupers && c->iStockMax == 1 && c->iSpecialGaugeTokens >= 1)
        return c->iSpecialMax;
    return c->iSpecialGauge;
}

/* the super flash: the bar was spent - the background darkens, a sting plays */
static void vSuperFlashTick(int bFight)
{
    int s;
    if (bFight && getenv("TD_TEST") && getenv("TD_FULLBAR") && !giSupFlash && gdwFrame % 300 == 0)
        gkgtLoadedCharacter[0].iSpecialGaugeTokens = 1;
    for (s = 0; s < 2; s++) {
        int t = gkgtLoadedCharacter[s].iSpecialGaugeTokens;
        /* (only a stock spent by a move's own gauge step counts: the round start resets the bars too,
           and watching the bar for a drop played the sting between rounds) */
        if (bFight && S.bSupers && gbSupSpent[s] && giFinishSlot < 0 && !gbFinishDone) {
            giSupFlash = 50;
            if (!bMkPlayWav("super.wav"))
                vPlaySysSound("FX6.wav");       /* (the game's own effect) */
            giFlashTicks = 6;
            if (getenv("TD_TEST"))
                vPlatLog("TEST super flash p%d", s + 1);
        }
        giSupPrevTok[s] = t;
        gbSupSpent[s] = 0;
    }
    if (giSupFlash > 0)
        giSupFlash--;
    if (getenv("TD_TEST") && getenv("TD_BARLOG") && bFight && gdwFrame % 120 == 0)
        vPlatLog("TEST bars p1 %d/%d max %d  p2 %d/%d", gkgtLoadedCharacter[0].iSpecialGaugeTokens, gkgtLoadedCharacter[0].iSpecialGauge,
                 gkgtLoadedCharacter[0].iStockMax, gkgtLoadedCharacter[1].iSpecialGaugeTokens, gkgtLoadedCharacter[1].iSpecialGauge);
}

/* battle.c: the CPU leaves out dodges ("dodge", "dodge 2", "ceiling dodge") */
int iArcadeCpuSkipsCommand(kgt_character_struct *c, int iCommand)
{
    char sz[32];
    int i;
    if (!S.bEnabled || iCommand < 1 || iCommand > 100)
        return 0;
    if (iSuperKind(c, iCommand - 1) && iArcadeSkipCommand(c == &gkgtLoadedCharacter[1], iCommand - 1))
        return 1;               /* no Finisher, no super without a full bar */
    if (!S.bCpuNoDodge)
        return 0;
    for (i = 0; i < 31 && c->kgtCommands[iCommand - 1].szName[i]; i++)
        sz[i] = (char)tolower((unsigned char)c->kgtCommands[iCommand - 1].szName[i]);
    sz[i] = 0;
    return strstr(sz, "dodge") != NULL;
}

/* ---- the continue: a taunt of the player's fighter ---- */
static void vPlayTauntSound(int iSlot)
{
    kgt_character_struct *c = pSlotChar(iSlot);
    int i, n = 0, aiSnd[16];
    if (!c || !c->kgtCore.pkgtSounds)
        return;
    for (i = 0; i < c->kgtCore.iActionsCount && !n; i++) {
        int st, k;
        if (!bStartsWithI(c->kgtCore.pSkillsAlloc[i].szName, "taunt"))
            continue;
        st = (WORD)c->kgtCore.pSkillsAlloc[i].shStartingStepIdx;
        for (k = 1; k < 80 && n < 16; k++) {
            kgtSkill *p = &c->kgtCore.pSkillScriptsAlloc[st + k];
            if (p->cSkillType == 0)
                break;
            if (p->cSkillType == 0x03) {
                int w = *(WORD *)((BYTE *)p + 2);
                if (w > 0 && w < c->kgtCore.iSoundsCount)
                    aiSnd[n++] = w;
            }
        }
    }
    if (n)
        vHandlePlayingSingleSound(&c->kgtCore.pkgtSounds[aiSnd[rand() % n]]);
    else
        vPlayCharSound(iSlot, "laugh|taunt|come on|yeah", 1);
}

/* ---- select screens: a time limit (the highlighted fighter is taken), then for versus the stage ---- */
static int gbStageChosen, giStageCur, giStageTicks, giStageLast[2];
static int giStageList[50], giStageCount;
static BYTE *gapStageThumb[50];
static int gaiThumbW[50], gaiThumbH[50], gbThumbTried[50];

static void vSelectTick(kgtEngineObject *pSelect)
{
    int i;
    if (!pSelect) {
        gpSelObj = NULL;
        gbSelAuto = 0;
        gbStageSel = 0;
        return;
    }
    if (pSelect != gpSelObj) {
        gpSelObj = pSelect;
        giSelTicks = S.iSelectSeconds * TICKS;
        gbSelAuto = 0;
        gbStageChosen = 0;
        gbPickPending = 1;              /* (bookkeeping: the picks count when the fight starts) */
        vKodesOff();
    }
    if (S.iSelectSeconds && !gbStageSel) {
        if (giSelTicks > 0)
            giSelTicks--;
        else
            gbSelAuto = 1;
    }
    /* versus: both have chosen -> the stage */
    if (gkgtGameState.kgtGameMode == GAME_MODE_VS_SINGLE && !gbDemoFight && !gbStageChosen && !gbStageSel
        && gkgtGameState.abPlayerChose[0] && gkgtGameState.abPlayerChose[1]) {
        giStageCount = 0;
        for (i = 0; i < 50; i++)
            if (bNameOk(gkgtKgtSystem.szStageNames[i]) && bFileThere(gkgtKgtSystem.szStageNames[i], ".stage")) {
                int j, bDup = 0;     /* (the test build lists each stage file once) */
                for (j = 0; j < giStageCount; j++)
                    if (!_stricmp(gkgtKgtSystem.szStageNames[giStageList[j]], gkgtKgtSystem.szStageNames[i])) bDup = 1;
                if (!bDup)
                    giStageList[giStageCount++] = i;
            }
        if (giStageCount == 0) {
            gbStageChosen = 1;
            return;
        }
        gbStageSel = 1;
        gbSelAuto = 0;
        giStageCur = 0;                 /* RANDOM */
        giStageTicks = S.iSelectSeconds ? S.iSelectSeconds * TICKS : -1;
        giStageLast[0] = giRaw[0];
        giStageLast[1] = giRaw[1];
    }
}

static void vStageChoose(void)
{
    int k = giStageCur == 0 ? rand() % giStageCount : giStageCur - 1;
    giConfigTestplayStageNb = giStageList[k];
    gbStageChosen = 1;
    vKodesOff();
    if (S.bKodes && !getenv("TD_STAGE"))
        vKodeStart();                   /* (the versus screen with the Kombat Kodes first) */
    else
        gbStageSel = 0;
}

static void vStageSelTick(void)
{
    int c, n = giStageCount + 1;
    if (giKodeTicks > 0) {
        if (!bKodeTick())
            gbStageSel = 0;
        return;
    }
    if (getenv("TD_TEST") && getenv("TD_STAGE")) {     /* (test: pick list entry TD_STAGE) */
        giStageCur = atoi(getenv("TD_STAGE")) % n;
        vStageChoose();
        return;
    }
    for (c = 0; c < 2; c++) {
        int iNew = giRaw[c] & ~giStageLast[c];
        giStageLast[c] = giRaw[c];
        if (iNew & 4) giStageCur = (giStageCur + n - 1) % n;
        if (iNew & 8) giStageCur = (giStageCur + 1) % n;
        if (iNew & 1) giStageCur = (giStageCur + n - 1) % n;
        if (iNew & 2) giStageCur = (giStageCur + 1) % n;
        if (iNew & IN_BUTTONS) {
            vStageChoose();
            return;
        }
    }
    if (giStageTicks > 0 && --giStageTicks == 0) {
        vStageChoose();                 /* time up: the highlighted one (RANDOM unless moved) */
    }
}

/* an 8-bit bitmap (own palette in front) scaled into the frame */
static void vBlit8(const BYTE *pData, int sw, int sh, int dx, int dy, int dw, int dh)
{
    WORD pal[256];
    int x, y, i;
    for (i = 0; i < 256; i++)
        pal[i] = wColor(pData[i * 4 + 2] >> 3, pData[i * 4 + 1] >> 3, pData[i * 4] >> 3);
    for (y = 0; y < dh; y++) {
        int yy = dy + y, sy = y * sh / dh;
        WORD *d;
        if (yy < 0 || yy >= 480) continue;
        d = (WORD *)gpFrameBits + yy * giFbW;
        for (x = 0; x < dw; x++) {
            int xx = dx + giDrawDX + x;
            if (xx < giClipL || xx >= giClipR) continue;
            d[xx] = pal[pData[0x400 + sy * sw + x * sw / dw]];
        }
    }
}

/* the stage's name as the stage select shows it (at most 18 letters) */
static void vStageLabel(char *szOut, const char *szStage)
{
    static const char *const aszMap[][2] = { { "Camp crystal lake 2", "Crystal Lake 2" },
        { "Baltimore State Hospital", "Baltimore Hospital" }, { "Carnivorous Cornfield", "Cornfield" } };
    int k;
    for (k = 0; k < (int)(sizeof(aszMap) / sizeof(aszMap[0])); k++)
        if (!_stricmp(szStage, aszMap[k][0]))
            szStage = aszMap[k][1];
    vUpper(szOut, szStage, 18);
}

static void vDrawStageSel(void)
{
    char sz[64], szN[40];
    int i, y, top, iShow = 13, k;
    if (giKodeTicks > 0) {
        vDrawKode();
        return;
    }
    vFill(0, 0, 640, 480, wColor(0, 0, 0), 0);
    vTitle("SELECT STAGE", -1, 14, 4, 31, 4, 4);
    if (giStageTicks > 0) {
        sprintf(sz, "%d", (giStageTicks + TICKS - 1) / TICKS);
        vText(sz, 632 - iTextWidth(sz, 4), 14, 4, 31, 24, 0);
    }
    top = giStageCur - iShow / 2;
    if (top > giStageCount + 1 - iShow) top = giStageCount + 1 - iShow;
    if (top < 0) top = 0;
    for (i = top, y = 76; i < giStageCount + 1 && i < top + iShow; i++, y += 28) {
        if (i == 0)
            strcpy(szN, "RANDOM");
        else
            vStageLabel(szN, gkgtKgtSystem.szStageNames[giStageList[i - 1]]);
        if (i == giStageCur) {
            vFill(14, y - 4, 300, 24, wColor(10, 0, 0), 0);
            vText(szN, 22, y, 2, 31, 24, 0);
        } else {
            vText(szN, 22, y, 2, 25, 25, 25);
        }
    }
    /* preview */
    vFill(328, 92, 300, 228, wColor(8, 8, 8), 0);
    k = giStageCur - 1;
    if (k >= 0) {
        if (!gbThumbTried[k]) {
            char szFile[400];
            gbThumbTried[k] = 1;
            sprintf(szFile, "%s\\arcade_art\\stage_thumbs\\%s.bmp", gszCurrentDirectory, gkgtKgtSystem.szStageNames[giStageList[k]]);
            if (!iLoadBmp8(szFile, &gaiThumbW[k], &gaiThumbH[k], &gapStageThumb[k]))
                gapStageThumb[k] = NULL;
        }
        if (gapStageThumb[k])
            vBlit8(gapStageThumb[k], gaiThumbW[k], gaiThumbH[k], 334, 98, 288, 216);
        else {
            vStageLabel(szN, gkgtKgtSystem.szStageNames[giStageList[k]]);
            vText(szN, 478 - iTextWidth(szN, 2) / 2, 196, 2, 31, 31, 31);
        }
    } else {
        vText("?", 478 - 24, 170, 6, 31, 4, 4);
    }
    vText("UP / DOWN: STAGE    BUTTON: OK", -1, 440, 2, 24, 24, 24);
}

/* brain.c: the reactive CPU on? (not in the demo fights: they stay the game's own) */
int iArcadeBrainEnabled(void)
{
    return S.bEnabled && S.bCpuBrain && !gbDemoFight && giFinishSlot < 0;
}

/* main.c (vHandleDrawing): before drawing layer iLayer; the fatality darkness goes over what is
   behind the fighters */
/* ================================================================================================
   The burn (kick at FINISH HIM, every fighter without a custom fatality of his own): the victim
   bursts into flames, glows white-hot, and what is left is a charred skeleton (our own sprites,
   rendered in Blender: arcade_art\sprites\charred_human / charred_doll (Chucky) / charred_creature
   (PumpkinHead)) that stands smoking a moment and collapses into a heap of bones.
   ================================================================================================ */
int iSprSet(const char *szName);
int iSprFrames(int iSet);
void vSprDraw(int iSet, int iFrame, int iX, int iY, int iHeight, int bFlip, int iAlpha, int iTint);
#ifndef giCameraY
#define giCameraY BSS(int, giCameraY)
#endif

static int giBurnSet = -1, giBurnFrame, giBurnAlpha, giBurnTint, giBurnH, giBurnFlip, giBurnX, giBurnGy;
static int vBurnDrawPending;
static void vBurnDraw(void);

static int iBurnSet(kgt_character_struct *vc)
{
    const char *n = vc->kgtCore.szName;
    if (!S.bEnabled)
        return -1;
    if (_strnicmp(n, "chucky", 6) == 0)
        return iSprSet("charred_doll");
    if (_strnicmp(n, "pumpkin", 7) == 0)
        return iSprSet("charred_creature");
    if (_strnicmp(n, "zmini", 5) == 0)
        return -1;
    return iSprSet("charred_human");
}

/* the victim's standing height on the screen: his standing picture's height */
static int iStandHeight(kgt_character_struct *c)
{
    int st, k, sk = c->shSkillIdxStanding;
    if (sk <= 0 || sk >= c->kgtCore.iActionsCount)
        return 280;
    st = (WORD)c->kgtCore.pSkillsAlloc[sk].shStartingStepIdx;
    for (k = 0; k < 30; k++) {
        BYTE *b = (BYTE *)&c->kgtCore.pSkillScriptsAlloc[st + k];
        if (b[0] == 0x0c) {
            int im = *(WORD *)(b + 3) & 0x1fff;
            int h = c->kgtCore.pImageHeaders[im].iHeight;
            return h > 60 && h < 460 ? h : 280;
        }
    }
    return 280;
}

static void vBurnStart(kgt_character_struct *wc, kgtEngineObject *wo, kgt_character_struct *vc, kgtEngineObject *vo)
{
    int v = (int)(vc - &gkgtLoadedCharacter[0]), w = v ^ 1;
    giBurnSet = iBurnSet(vc);
    giCust = 10;
    giCustT = 0;
    gbFinisherStarted = 1;
    giFinSkill = -1;
    giFinishTicks = 14 * TICKS;
    giFinishTextTicks = 0;
    giBurnH = iStandHeight(vc);
    if (_strnicmp(vc->kgtCore.szName, "pumpkin", 7) == 0)
        giBurnH = giBurnH * 85 / 100;       /* (his picture includes the raised claws) */
    giBurnFlip = wo->iPosX > vo->iPosX ? 0 : 1;   /* the sprites face right: facing the winner */
    giBurnShow = 0;
    giBurnFrame = 0;
    giBees = _strnicmp(wc->kgtCore.szName, "candyman", 8) == 0;
    if (giBees) {
        gszFatName = "SWEETS TO THE SWEET";
        vPlayCharSound(w, "be_my_victim|come_to_me|you're mine", 1);
        return;
    }
    vPlayCharSound(w, "fire|flame|burn", 1);
    vPlayCharSound(w, "laugh", 1);
    (void)wc;
}

static void vBurnTick(void)
{
    int v = giFinishSlot, w;
    kgt_character_struct *vc, *wc;
    kgtEngineObject *vo, *wo;
    if (v < 0) { giCust = 0; giBurnShow = 0; return; }
    w = v ^ 1;
    vc = pSlotChar(v); wc = pSlotChar(w);
    if (!vc || !wc || !(vo = vc->pkgtoSelf) || !(wo = wc->pkgtoSelf)) { giCust = 0; return; }
    if (gkgtGameState.bPaused || iArcadeTickFrozen())
        return;
    giCustT++;
    if (!(giBees && giCustT > 1))
        giBurnX = vo->iPosX >> 16;
    giBurnGy = vo->iGroundY >> 16;
    switch (giCust) {
    case 10:    /* engulfed: he glows fire-orange, flickering, hotter and hotter */
    {
        int heat = giCustT < 70 ? giCustT : 70;
        if (giBees) {   /* Candyman: the bees swarm over him, he darkens under them */
            int sk = iFindSkill(wc, "Coat opened");
            wo->iStateFlags = (wo->iStateFlags & ~0x1f) | 4;
            if (sk > 0) vPinImg(wo, wc, sk, 951);
            if (giCustT == 1)
                vBeeInit((wo->iPosX >> 16) + (giBurnFlip ? 25 : -25), (wo->iGroundY >> 16) - iStandHeight(wc) * 70 / 100,
                    iVisMidX(vc, vo), giBurnGy, giBurnH, wo->iPosX < vo->iPosX ? 1 : -1);
            if (giCustT == 2) vPlayCharSound(w, "bee swarm|bees", 0);
            if (giCustT % 40 == 20) vPlayCharSound(w, "bees|bee swarm", 1);
            if (giCustT % 7 == 3 && giCustT > 60 && giCustT < 320)     /* (stung all over: blood out of the swarm) */
                vMkBlood(wo, vo, giFunVX + rand() % 50 - 25, giBurnGy - giBurnH * (20 + rand() % 75) / 100, 3);
            if (giCustT == 60 || giCustT == 170 || giCustT == 270)
                vPlayCharSound(v, "scream|aah|hurt|pain", 1);
            vo->iColorRed = vo->iColorGreen = vo->iColorBlue = -heat / 9;
            vo->iPosX = (giBurnX + ((giCustT / 3) & 1 ? 2 : -2)) << 16;
            if (giCustT > 1) {
                /* the swarm on him stays on him: it moves with his picture */
                int nx = iVisMidX(vc, vo), d = nx - giFunVX, i;
                if (d > 40 || d < -40) d = d > 0 ? 40 : -40;
                if (d) {
                    for (i = 0; i < BEE_BODY; i++) gaBeeHX[i] = (short)(gaBeeHX[i] + d);
                    giFunVX += d;
                }
            }
        } else {
        vo->iColorRed = 2 + heat / 9 + rand() % 3;
        vo->iColorGreen = heat / 20 + rand() % 2;
        vo->iColorBlue = -3 - heat / 10;
        }
        {
        /* (the bees: the same steps, after the swarm has had him for a good while) */
        int ct = giBees ? giCustT - 330 + 70 : giCustT;
        if (giCustT % 6 == 0 && !giBees)
            vMkShake(2, 6);
        if (ct == 8 && !giBees)
            vPlayCharSound(v, "scream|aah|hurt|pain", 1);
        if (ct == 40 && !giBees)
            vPlayCharSound(v, "scream|aah|hurt|pain", 1);
        if (giBees && ct >= 70) {
            /* under the swarm he bursts: the pieces thrown out of it, the bees go */
            int a[7], k, x, y;
            Gib *g;
            giGibN = giChainN = 0;
            giGibV = v;
            giGibH = giBurnH;
            giGibGy = giBurnGy;
            giGibDir = wo->iPosX < vo->iPosX ? 1 : -1;
            gbBodyGone[v] = 1;
            vGibParts(v, a);
            for (k = 0; k < 7; k++) {
                if (a[k] < 0) continue;
                vGibPoint(k, giFunVX, &x, &y);
                g = pGibAdd(a[k], x, y, (rand() % 2 ? 1 : -1) * (300 + rand() % 800), -(800 + rand() % 900));
                if (g && k) g->bFlat = 1;
                if (g && !k) vHeadZone(g, giFunVX);
            }
            vGibChunks(10, giFunVX, giBurnGy - giBurnH * 55 / 100, giBurnH / 6);
            for (k = 0; k < 3; k++)
                vMkBlood(wo, vo, giFunVX + rand() % 60 - 30, giBurnGy - giBurnH * (30 + rand() % 50) / 100, 8);
            vMkShake(MK_SHAKE_KO + 3, 40);
            vPlayCharSound(w, "belly|blood|hack", 1);
            vPlayCharSound(v, "blood", 0);
            vo->iColorRed = vo->iColorGreen = vo->iColorBlue = 0;
            giBeeLeave = 1;
            giCust = 11;
            giCustT = 0;
            break;
        }
        if (ct >= 70) {
            /* white hot: the body fades, the charred skeleton shows through */
            giBurnShow = 1;
            giBurnFrame = 0;
            giBurnAlpha = (ct - 70) * 256 / 30;
            giBurnTint = 0;
            vo->iColorBlendtype = 4;
            vo->iColorAlpha = 32 - (ct - 70) * 32 / 30;
            if (vo->iColorAlpha < 0) vo->iColorAlpha = 0;
        }
        if (ct < 100)
            break;
        }
        {
            gbBodyGone[v] = 1;
            vo->iColorRed = vo->iColorGreen = vo->iColorBlue = 0;
            giBurnAlpha = 256;
            vMkShake(MK_SHAKE_KO, 20);
            giCust = 11;
            giCustT = 0;
        }
        break;
    }
    case 11:    /* the skeleton stands there, smoking */
        giBurnFrame = (giCustT / 8) % 4;
        if (giBees) {   /* (the bees lift away, the skeleton is left) */
            int sk = iFindSkill(wc, "Coat opened");
            if (!giBeeLeave) giBeeLeave = 1;
            wo->iStateFlags = (wo->iStateFlags & ~0x1f) | 4;
            if (sk > 0) vPinImg(wo, wc, sk, 951);
        }
        if (giBees && giCustT >= 90) {
            giCust = 13;            /* (no skeleton: straight to the end) */
            giCustT = 0;
            break;
        }
        if (giCustT >= 50) {
            vPlayCharSound(v, "bone|crack|fall|land", 0);
            giCust = 12;
            giCustT = 0;
        }
        break;
    case 12:    /* it collapses into a heap */
        giBurnFrame = 4 + giCustT / 4;
        if (giCustT == 30)
            vMkShake(2, 10);
        if (giBurnFrame >= iSprFrames(giBurnSet) - 1) {
            giBurnFrame = iSprFrames(giBurnSet) - 1;
            giCust = 13;
            giCustT = 0;
        }
        break;
    case 13:
        if (giCustT == 25) {
            vPlayCharSound(w, "laugh", 1);
            vForceFatality();
            gbBodyGone[v] = 1;
            giCust = 0;          /* (the heap stays drawn until the round ends) */
        }
        break;
    }
}

static void vGibDrawPieces(int bFlying);
/* Candyman's bees: a real swarm - thousands of bees, each flying on its own: out of his coat, over
   the victim until he is buried in them, and across everything in front of Candyman; then off */


static int giBeeT;
/* the middle of an object's current picture, stage x: its image step puts the picture at an offset */
static int iVisMidX(kgt_character_struct *c, kgtEngineObject *o)
{
    int k, st = o->iSkillScriptIdx;
    for (k = 0; k < 12 && st - k >= 0; k++) {
        BYTE *b = (BYTE *)&c->kgtCore.pSkillScriptsAlloc[st - k];
        if (b[0] == 0x0c) {
            int im = *(WORD *)(b + 3) & 0x1fff, sx = *(short *)(b + 5), w = c->kgtCore.pImageHeaders[im].iWidth;
            int d = sx + w / 2;
            if (getenv("TD_TEST"))
                vPlatLog("TEST vis: pos %d sx %d w %d lr %d", o->iPosX >> 16, sx, w, o->iPlayerLookingRight);
            return (o->iPosX >> 16) + d;     /* (the picture is not mirrored around the position) */
        }
    }
    return o->iPosX >> 16;
}


static int iSoft(int iRange)            /* -iRange..iRange, bunched in the middle (no hard edges) */
{
    return ((rand() % (iRange + 1)) + (rand() % (iRange + 1)) + (rand() % (iRange + 1)) - 3 * iRange / 2) * 2 / 3;
}

static void vBeeInit(int iFromX, int iFromY, int iVicX, int iGy, int iH, int iDir)
{
    int i, x0, x1;
    giFunFX = iFromX; giFunFY = iFromY; giFunVX = iVicX; giFunVY = iGy - iH * 55 / 100; giFunR = iH * 62 / 100;
    (void)x0; (void)x1; (void)iDir;
    for (i = 0; i < BEE_N; i++) {
        gaBeeX[i] = (short)iFromX;
        gaBeeY[i] = (short)iFromY;
        if (i < BEE_BODY) {
            /* over his body: head narrow, shoulders and legs wider */
            int y = iGy - rand() % (iH + 36), f = (iGy - y) * 100 / (iH > 0 ? iH : 1), w;
            w = f > 84 ? iH / 5 : f > 50 ? iH / 3 : iH / 4;
            gaBeeHX[i] = (short)(iVicX + iSoft(w + 8));
            gaBeeHY[i] = (short)(y + iSoft(8));
        } else {
            /* the funnel: u = how far along from his chest to the victim (0..1000, they stream along
               it), v = across it (-1000..1000, bunched in the middle) */
            gaBeeHX[i] = (short)(-(rand() % 700));       /* (not out yet: they pour out over a while) */
            gaBeeHY[i] = (short)(iSoft(1000));
        }
    }
    giBeeOut = 0;
    giBeeLeave = 0;
    giBeeT = 0;
}

static void vBeeTick(void)
{
    int i;
    if (!giBees)
        return;
    giBeeT++;
    if (!giBeeLeave)
        giBeeOut = BEE_N;
    for (i = 0; i < giBeeOut; i++) {
        if (giBeeLeave) {
            /* off along the way they came: on past the victim and out of the screen */
            int d = giFunVX >= giFunFX ? 1 : -1;
            gaBeeX[i] += (short)(d * (5 + rand() % 7 + (giBeeLeave > 20 ? 4 : 0)));
            gaBeeY[i] += (short)((rand() % 5) - 2);
        } else if (i >= BEE_BODY) {
            /* along the funnel, widening from his chest to the victim, and round again */
            int u, r, tx, ty;
            gaBeeHX[i] += (short)(7 + i % 9);
            if (gaBeeHX[i] < 0) {
                gaBeeX[i] = (short)giFunFX; gaBeeY[i] = (short)giFunFY;
                continue;
            }
            if (gaBeeHX[i] >= 1000) {
                gaBeeHX[i] = (short)(gaBeeHX[i] - 1000);
                gaBeeX[i] = (short)giFunFX; gaBeeY[i] = (short)giFunFY;
            }
            u = gaBeeHX[i];
            r = 6 + giFunR * u / 1000;
            tx = giFunFX + (giFunVX - giFunFX) * u / 1000;
            ty = giFunFY + (giFunVY - giFunFY) * u / 1000 + gaBeeHY[i] * r / 1000;
            gaBeeX[i] += (short)((tx - gaBeeX[i]) / 2 + (rand() % 5) - 2);
            gaBeeY[i] += (short)((ty - gaBeeY[i]) / 2 + (rand() % 5) - 2);
        } else if (giBeeT < 75 + i % 60) {
            /* (the body ones come once the funnel has reached him: they wait at its mouth) */
            gaBeeX[i] = (short)(giFunVX + (giFunFX < giFunVX ? -20 : 20));
            gaBeeY[i] = (short)(giFunVY + iSoft(giFunR / 2));
        } else {
            int tx = gaBeeHX[i] + (rand() % 9) - 4, ty = gaBeeHY[i] + (rand() % 9) - 4;
            gaBeeX[i] += (short)((tx - gaBeeX[i]) / 7 + (rand() % 5) - 2);
            gaBeeY[i] += (short)((ty - gaBeeY[i]) / 7 + (rand() % 5) - 2);
        }
    }
    if (giBeeLeave && ++giBeeLeave > 130)
        giBeeOut = 0;           /* (all gone) */
}

static void vBeeDraw(void)
{
    int i;
    WORD *p = (WORD *)gpFrameBits, c0 = wColor(0, 0, 0), c1 = wColor(3, 3, 2), cg = wColor(17, 13, 3);
    if (!giBees || !p || !giBeeOut)
        return;
    for (i = 0; i < giBeeOut; i++) {
        int x, y, w, h, xx, yy;
        if (i >= BEE_BODY ? (gaBeeHX[i] < 0) : (giBeeT < 75 + i % 60 && !giBeeLeave))
            continue;
        x = gaBeeX[i] - WCAMX + giDrawDX; y = gaBeeY[i] - giCameraY; w = i < BEE_BODY ? 4 : 3; h = i < BEE_BODY ? 3 : 2;
        if (x < giClipL || x > giClipR - w || y < 1 || y > 480 - h)
            continue;
        for (yy = 0; yy < h; yy++)
            for (xx = 0; xx < w; xx++)
                p[(y + yy) * giFbW + x + xx] = ((xx + yy + i) % 3) ? c0 : c1;
        if (i % 37 == 0)
            p[y * giFbW + x] = cg;            /* (a glint of a wing / the stripes) */
        if (i % 29 == 0 && y > 2)
            p[(y - 1) * giFbW + x + 1] = wColor(12, 12, 13);
    }
}

static void vBurnDraw(void)
{
    if (!giBurnShow || giBurnSet < 0)
        return;
    vSprDraw(giBurnSet, giBurnFrame, giBurnX - WCAMX, giBurnGy - giCameraY, giBurnH, giBurnFlip, giBurnAlpha, giBurnTint);
}


/* ================================================================================================
   ARCADE: the body-part fatalities (Kick at FATALITY time).
   Leatherface - CHAINSAW MASSACRE: he revs the saw into the victim, saws and saws, and the body comes
   apart, the pieces thrown across the floor.
   Pinhead - HARVEST TIME: hooked chains shoot in from the dark, catch head, arms, chest and legs,
   pull taut ... and tear him apart, each piece dragged away on its chain.
   The pieces are our own cut-outs from the fighters' sprites: arcade_art\sprites\gibs\<character
   file name>\ head / torso / arm / arm_<weapon> / leg (/ tail).png
   ================================================================================================ */
void vSprSize(int iSet, int *pW, int *pH);
int iSprPng(const char *szRel);
int iSprFromRgba(const char *szName, const unsigned char *pRgba, int w, int h);
void vSprDrawRot(int iSet, int cx, int cy, int iPct, int iAngle, int bFlip, int iAlpha);
void vSprDrawRotXY(int iSet, int cx, int cy, int iPctX, int iPctY, int iAngle, int bFlip, int iAlpha);
int iSprAxis(int iSet);
int iSprBottom(int iSet, int iPct, int iAngle, int bFlip);


static const char *szGibFolder(int v)
{
    int k = giPlayerFileIndices[v];
    if (k < 0 || k >= 50)
        return NULL;
    return gkgtKgtSystem.szCharacterNames[k];
}

#include "gib_recipes.h"

/* collect real opaque blood/gore RGB texels from the fighter's own loaded Blood sprites
   (extracted from Terrordrome_2_10_3.exe) so severed stumps & chunks use real game blood texture */
static int iGibSampleBloodTex(kgt_character_struct *c, BYTE aTex[256][3], int bYellow)
{
    static const char *const aszB[] = { "Blood 01", "Blood 04", "Blood 05", "Blood 06", "Blood Up", "blood", NULL };
    int iSk, st0, st1, k, n = 0;
    if (!c || !c->kgtCore.pSkillsAlloc || !c->kgtCore.pSkillScriptsAlloc || !c->kgtCore.pImageHeaders)
        return 0;
    iSk = iFindSkillLike(c, aszB);
    if (iSk <= 0)
        return 0;
    st0 = (WORD)c->kgtCore.pSkillsAlloc[iSk].shStartingStepIdx;
    st1 = (iSk + 1 < c->kgtCore.iActionsCount) ? (WORD)c->kgtCore.pSkillsAlloc[iSk + 1].shStartingStepIdx : st0 + 32;
    for (k = st0; k < st1 && n < 256; k++) {
        const BYTE *st = (const BYTE *)&c->kgtCore.pSkillScriptsAlloc[k];
        int iImg, sw, sh, p, step;
        kgtImageHeader *im;
        BYTE *pDec = NULL;
        const BYTE *pPal, *pPix;
        if (st[0] != 0x0c) continue;
        iImg = (*(const WORD *)(st + 3)) & 0x3fff;
        if (iImg < 0 || iImg >= c->kgtCore.iImagesCount) continue;
        im = &c->kgtCore.pImageHeaders[iImg];
        sw = im->iWidth; sh = im->iHeight;
        if (!im->pAlloc || sw <= 0 || sh <= 0 || sw > 512 || sh > 512) continue;
        if (im->iSize) {
            pDec = (BYTE *)malloc((size_t)sw * (size_t)sh + 0x400);
            if (!pDec) continue;
            iKgtDecompress(pDec, (BYTE *)im->pAlloc, im->iSize);
            pPal = (im->iFlags & 1) ? pDec : (const BYTE *)&c->kgtCore.kgtPalettes[0];
            pPix = (im->iFlags & 1) ? pDec + 0x400 : pDec;
        } else {
            pPal = (im->iFlags & 1) ? (const BYTE *)im->pAlloc : (const BYTE *)&c->kgtCore.kgtPalettes[0];
            pPix = (im->iFlags & 1) ? (const BYTE *)im->pAlloc + 0x400 : (const BYTE *)im->pAlloc;
        }
        step = (sw * sh) / 180;
        if (step < 1) step = 1;
        for (p = 0; p < sw * sh && n < 256; p += step) {
            BYTE idx = pPix[p];
            if (!idx) continue;
            int r = pPal[idx * 4 + 2], g = pPal[idx * 4 + 1], b = pPal[idx * 4 + 0];
            if (r + g + b < 24) continue;
            if (bYellow) {
                int lum = (r * 3 + g * 2 + b) / 6;
                aTex[n][0] = (BYTE)(lum * 225 / 255);
                aTex[n][1] = (BYTE)(lum * 210 / 255);
                aTex[n][2] = (BYTE)(lum * 32  / 255);
            } else {
                aTex[n][0] = (BYTE)r;
                aTex[n][1] = (BYTE)g;
                aTex[n][2] = (BYTE)b;
            }
            n++;
        }
        free(pDec);
    }
    return n;
}

/* build one body-part SprSet from a clean-room GibRecipe + the fighter's own loaded .player file */
static int iGibFromRecipe(kgt_character_struct *c, const GibRecipe *r, int bYellow)
{
    char szKey[48];
    int sw, sh, gw = r->iW, gh = r->iH, x, y, p, mpos = 0, tot = gw * gh;
    kgtImageHeader *im;
    BYTE *pDec = NULL, *mask, *rgba;
    const BYTE *pPal, *pPix;
    BYTE aBloodTex[256][3];
    int nBloodTex;
    int iRet;

    snprintf(szKey, sizeof(szKey), "gr:%.28s:%d", r->szFighter, r->iPart);
    if (r->iImg < 0 || r->iImg >= c->kgtCore.iImagesCount)
        return -1;
    im = &c->kgtCore.pImageHeaders[r->iImg];
    sw = im->iWidth; sh = im->iHeight;
    if (!im->pAlloc || sw <= 0 || sh <= 0 || sw > 1024 || sh > 1024)
        return -1;
    mask = (BYTE *)calloc((size_t)tot, 1);
    rgba = (BYTE *)calloc((size_t)tot * 4, 1);
    if (!mask || !rgba) { free(mask); free(rgba); return -1; }

    /* decode 1-bit RLE mask */
    for (p = 0; p < r->iRleLen && mpos < tot; p++) {
        BYTE b = gabGibRle[r->iRleOff + p];
        BYTE v = b >> 7;
        int run = b & 0x7f;
        if (mpos + run > tot) run = tot - mpos;
        if (v) memset(mask + mpos, 1, (size_t)run);
        mpos += run;
    }

    if (im->iSize) {
        pDec = (BYTE *)malloc((size_t)sw * (size_t)sh + 0x400);
        if (!pDec) { free(mask); free(rgba); return -1; }
        iKgtDecompress(pDec, (BYTE *)im->pAlloc, im->iSize);
        pPal = (im->iFlags & 1) ? pDec : (const BYTE *)&c->kgtCore.kgtPalettes[c->iColor >= 0 && c->iColor < 8 ? c->iColor : 0];
        pPix = (im->iFlags & 1) ? pDec + 0x400 : pDec;
    } else {
        pPal = (im->iFlags & 1) ? (const BYTE *)im->pAlloc : (const BYTE *)&c->kgtCore.kgtPalettes[c->iColor >= 0 && c->iColor < 8 ? c->iColor : 0];
        pPix = (im->iFlags & 1) ? (const BYTE *)im->pAlloc + 0x400 : (const BYTE *)im->pAlloc;
    }

    nBloodTex = iGibSampleBloodTex(c, aBloodTex, bYellow);

    for (y = 0; y < gh; y++) {
        for (x = 0; x < gw; x++) {
            int sx, sy, dCut = 99;
            BYTE idx = 0;
            BYTE *d;
            if (!mask[y * gw + x])
                continue;
            sx = r->iOx + (r->bFlip ? (gw - 1 - x) : x);
            sy = r->iOy + y;
            if (sx >= 0 && sx < sw && sy >= 0 && sy < sh)
                idx = pPix[sy * sw + sx];
            /* skip halo pixels outside the real sprite (keeps natural sprite silhouette crisp!) */
            if (!idx)
                continue;
            /* measure distance (1..4px) to a true severed cut seam (require >= 3 opaque source pixels
               across the cut boundary so natural outer edges never get highlighted — gore ONLY at cuts!) */
            if (r->iPart != 0) {
                int dy, dx, nCutPts = 0;
                for (dy = -4; dy <= 4; dy++) {
                    for (dx = -4; dx <= 4; dx++) {
                        int d2 = dx * dx + dy * dy;
                        int nx = x + dx, ny = y + dy;
                        if (d2 > 16) continue;
                        if (nx < 0 || nx >= gw || ny < 0 || ny >= gh || !mask[ny * gw + nx]) {
                            int nsx = r->iOx + (r->bFlip ? (gw - 1 - nx) : nx);
                            int nsy = r->iOy + ny;
                            if (nsx >= 0 && nsx < sw && nsy >= 0 && nsy < sh && pPix[nsy * sw + nsx]) {
                                int dist = 1;
                                nCutPts++;
                                while (dist * dist < d2) dist++;
                                if (dist < dCut) dCut = dist;
                            }
                        }
                    }
                }
                if (nCutPts < 3)
                    dCut = 99;
            }
            d = rgba + (size_t)(y * gw + x) * 4;
            {
                int sr = pPal[idx * 4 + 2], sg = pPal[idx * 4 + 1], sb = pPal[idx * 4 + 0];
                if (dCut <= 4) {
                    int h = (x * 37 + y * 91 + r->iPart * 17) & 255;
                    int br, bg, bb, wgt;
                    if (nBloodTex > 0) {
                        int ti = h % nBloodTex;
                        br = aBloodTex[ti][0]; bg = aBloodTex[ti][1]; bb = aBloodTex[ti][2];
                    } else {
                        int shd = 60 + (h % 45);
                        br = (bYellow ? 190 : 145) * shd / 100;
                        bg = (bYellow ? 175 : 16)  * shd / 100;
                        bb = (bYellow ? 24  : 14)  * shd / 100;
                    }
                    /* deep clotted wound at the severed rim (1-2px), feathered blood soak into clothes/skin (3-4px) */
                    if (dCut <= 1) {
                        br = br * 58 / 100; bg = bg * 48 / 100; bb = bb * 48 / 100;
                        wgt = 95;
                    } else if (dCut == 2) {
                        br = br * 82 / 100; bg = bg * 78 / 100; bb = bb * 78 / 100;
                        wgt = 80;
                    } else if (dCut == 3) {
                        wgt = ((h & 3) == 0) ? 20 : 52;
                    } else {
                        wgt = ((h & 1) == 0) ? 0 : 28;
                    }
                    d[0] = (BYTE)((br * wgt + sr * (100 - wgt)) / 100);
                    d[1] = (BYTE)((bg * wgt + sg * (100 - wgt)) / 100);
                    d[2] = (BYTE)((bb * wgt + sb * (100 - wgt)) / 100);
                    d[3] = 255;
                } else {
                    d[0] = (BYTE)sr;
                    d[1] = (BYTE)sg;
                    d[2] = (BYTE)sb;
                    d[3] = 255;
                }
            }
        }
    }
    free(pDec);
    free(mask);
    iRet = iSprFromRgba(szKey, rgba, gw, gh);
    free(rgba);
    return iRet;
}

/* slice a body part from a fighter's loaded standing sprite (fallback if no recipe exists) */
static int iGibSliceSprite(const char *szKey, const BYTE *pPix, const BYTE *pPal, int sw, int sh,
                           int x0, int y0, int x1, int y1, int bYellow, int iCutMask)
{
    int cw, ch, x, y, tx0, ty0, tx1, ty1, tw, th;
    unsigned char *tmp, *out;
    int iRet;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= sw) x1 = sw - 1;
    if (y1 >= sh) y1 = sh - 1;
    cw = x1 - x0 + 1; ch = y1 - y0 + 1;
    if (cw < 4 || ch < 4)
        return -1;
    tmp = (unsigned char *)calloc((size_t)cw * (size_t)ch * 4, 1);
    if (!tmp)
        return -1;
    tx0 = cw; ty0 = ch; tx1 = -1; ty1 = -1;
    for (y = 0; y < ch; y++) {
        for (x = 0; x < cw; x++) {
            BYTE idx = pPix[(y0 + y) * sw + (x0 + x)];
            int jT = (iCutMask & 1) ? ((x * 7 + 3) % 5) - 2 : 0;
            int jB = (iCutMask & 2) ? ((x * 11 + 1) % 5) - 2 : 0;
            int jL = (iCutMask & 4) ? ((y * 7 + 2) % 5) - 2 : 0;
            int jR = (iCutMask & 8) ? ((y * 13 + 4) % 5) - 2 : 0;
            int dEdge = 99;
            unsigned char *d;
            if (!idx)
                continue;
            if ((iCutMask & 1) && y < jT + 2) continue;
            if ((iCutMask & 2) && y > ch - 1 - (jB + 2)) continue;
            if ((iCutMask & 4) && x < jL + 2) continue;
            if ((iCutMask & 8) && x > cw - 1 - (jR + 2)) continue;
            if (iCutMask & 1) { int t = y - (jT + 2); if (t < dEdge) dEdge = t; }
            if (iCutMask & 2) { int t = (ch - 1 - (jB + 2)) - y; if (t < dEdge) dEdge = t; }
            if (iCutMask & 4) { int t = x - (jL + 2); if (t < dEdge) dEdge = t; }
            if (iCutMask & 8) { int t = (cw - 1 - (jR + 2)) - x; if (t < dEdge) dEdge = t; }
            d = tmp + ((size_t)y * (size_t)cw + (size_t)x) * 4;
            if (dEdge <= 2) {
                d[0] = bYellow ? 195 : 155;
                d[1] = bYellow ? 180 : 18;
                d[2] = bYellow ? 28  : 18;
                d[3] = 255;
            } else {
                d[0] = pPal[idx * 4 + 2];
                d[1] = pPal[idx * 4 + 1];
                d[2] = pPal[idx * 4 + 0];
                d[3] = 255;
            }
            if (x < tx0) tx0 = x;
            if (x > tx1) tx1 = x;
            if (y < ty0) ty0 = y;
            if (y > ty1) ty1 = y;
        }
    }
    if (tx1 < tx0 || ty1 < ty0) {
        free(tmp);
        return -1;
    }
    tw = tx1 - tx0 + 1; th = ty1 - ty0 + 1;
    if (tw < 4 || th < 4) {
        free(tmp);
        return -1;
    }
    out = (unsigned char *)malloc((size_t)tw * (size_t)th * 4);
    if (!out) {
        free(tmp);
        return -1;
    }
    for (y = 0; y < th; y++)
        memcpy(out + (size_t)y * (size_t)tw * 4, tmp + ((size_t)(ty0 + y) * (size_t)cw + (size_t)tx0) * 4, (size_t)tw * 4);
    free(tmp);
    iRet = iSprFromRgba(szKey, out, tw, th);
    free(out);
    return iRet;
}

static void vGibGenFromChar(int v, const char *f, int aiSet[7])
{
    kgt_character_struct *c = pSlotChar(v);
    int iSk, st0, st1, k, iImg = -1, sw, sh, bx0, by0, bx1, by1, bw, bh, x, y, bYellow;
    kgtImageHeader *im;
    BYTE *pDec = NULL;
    const BYTE *pPal, *pPix;
    char szKey[48];
    if (!c || !c->kgtCore.pSkillsAlloc || !c->kgtCore.pSkillScriptsAlloc || !c->kgtCore.pImageHeaders)
        return;
    /* check cache first */
    snprintf(szKey, sizeof(szKey), "gg:%.36s:0", f);
    aiSet[0] = iSprFromRgba(szKey, NULL, 0, 0);
    /* (note: iSprFromRgba returns -1 on NULL; check via standing sprite once per fighter) */
    iSk = (WORD)c->shSkillIdxStanding;
    if (iSk >= c->kgtCore.iActionsCount) iSk = 1;
    st0 = (WORD)c->kgtCore.pSkillsAlloc[iSk].shStartingStepIdx;
    st1 = (iSk + 1 < c->kgtCore.iActionsCount) ? (WORD)c->kgtCore.pSkillsAlloc[iSk + 1].shStartingStepIdx : st0 + 32;
    for (k = st0; k < st1; k++) {
        const BYTE *st = (const BYTE *)&c->kgtCore.pSkillScriptsAlloc[k];
        if (st[0] == 0x0c) { iImg = (*(const WORD *)(st + 3)) & 0x3fff; break; }
    }
    if (iImg < 0 || iImg >= c->kgtCore.iImagesCount)
        return;
    im = &c->kgtCore.pImageHeaders[iImg];
    sw = im->iWidth; sh = im->iHeight;
    if (!im->pAlloc || sw < 16 || sh < 16 || sw > 1024 || sh > 1024)
        return;
    if (im->iSize) {
        pDec = (BYTE *)malloc((size_t)sw * (size_t)sh + 0x400);
        if (!pDec) return;
        iKgtDecompress(pDec, (BYTE *)im->pAlloc, im->iSize);
        pPal = (im->iFlags & 1) ? pDec : (const BYTE *)&c->kgtCore.kgtPalettes[c->iColor >= 0 && c->iColor < 8 ? c->iColor : 0];
        pPix = (im->iFlags & 1) ? pDec + 0x400 : pDec;
    } else {
        pPal = (im->iFlags & 1) ? (const BYTE *)im->pAlloc : (const BYTE *)&c->kgtCore.kgtPalettes[c->iColor >= 0 && c->iColor < 8 ? c->iColor : 0];
        pPix = (im->iFlags & 1) ? (const BYTE *)im->pAlloc + 0x400 : (const BYTE *)im->pAlloc;
    }
    bx0 = sw; by0 = sh; bx1 = -1; by1 = -1;
    for (y = 0; y < sh; y++)
        for (x = 0; x < sw; x++)
            if (pPix[y * sw + x]) {
                if (x < bx0) bx0 = x;
                if (x > bx1) bx1 = x;
                if (y < by0) by0 = y;
                if (y > by1) by1 = y;
            }
    bw = bx1 - bx0 + 1; bh = by1 - by0 + 1;
    if (bw < 16 || bh < 24) {
        free(pDec);
        return;
    }
    bYellow = _strnicmp(c->kgtCore.szName, "tall", 4) == 0;
    snprintf(szKey, sizeof(szKey), "gg:%.36s:h", f);
    aiSet[0] = iGibSliceSprite(szKey, pPix, pPal, sw, sh, bx0, by0, bx1, by0 + bh * 23 / 100, bYellow, 2);
    snprintf(szKey, sizeof(szKey), "gg:%.36s:t", f);
    aiSet[1] = iGibSliceSprite(szKey, pPix, pPal, sw, sh, bx0 + bw * 22 / 100, by0 + bh * 20 / 100, bx0 + bw * 78 / 100, by0 + bh * 57 / 100, bYellow, 15);
    snprintf(szKey, sizeof(szKey), "gg:%.36s:a1", f);
    aiSet[2] = iGibSliceSprite(szKey, pPix, pPal, sw, sh, bx0 + bw * 54 / 100, by0 + bh * 21 / 100, bx1, by0 + bh * 58 / 100, bYellow, 4);
    snprintf(szKey, sizeof(szKey), "gg:%.36s:a2", f);
    aiSet[3] = iGibSliceSprite(szKey, pPix, pPal, sw, sh, bx0, by0 + bh * 21 / 100, bx0 + bw * 46 / 100, by0 + bh * 58 / 100, bYellow, 8);
    if (aiSet[3] < 0) aiSet[3] = aiSet[2];
    if (aiSet[2] < 0) aiSet[2] = aiSet[3];
    snprintf(szKey, sizeof(szKey), "gg:%.36s:l1", f);
    aiSet[4] = iGibSliceSprite(szKey, pPix, pPal, sw, sh, bx0 + bw * 46 / 100, by0 + bh * 53 / 100, bx1, by1, bYellow, 5);
    snprintf(szKey, sizeof(szKey), "gg:%.36s:l2", f);
    aiSet[5] = iGibSliceSprite(szKey, pPix, pPal, sw, sh, bx0, by0 + bh * 53 / 100, bx0 + bw * 54 / 100, by1, bYellow, 9);
    if (aiSet[5] < 0) aiSet[5] = aiSet[4];
    if (aiSet[4] < 0) aiSet[4] = aiSet[5];
    free(pDec);
}

/* the victim's pieces: index 0 head, 1 torso, 2 arm (the weapon one when there is one), 3 arm,
   4 leg, 5 leg, 6 tail; -1 = none */
static void vGibParts(int v, int aiSet[7])
{
    char sz[200];
    const char *f = szGibFolder(v);
    int k;
    for (k = 0; k < 7; k++) aiSet[k] = -1;
    if (!f || !S.bEnabled)
        return;
    snprintf(sz, sizeof(sz), "gibs\\%s\\head.png", f); aiSet[0] = iSprPng(sz);
    snprintf(sz, sizeof(sz), "gibs\\%s\\torso.png", f); aiSet[1] = iSprPng(sz);
    snprintf(sz, sizeof(sz), "gibs\\%s\\arm.png", f); aiSet[3] = iSprPng(sz);
    aiSet[2] = aiSet[3];
    {
        WIN32_FIND_DATAA fd;
        HANDLE h;
        snprintf(sz, sizeof(sz), "arcade_art\\sprites\\gibs\\%s\\arm_*.png", f);
        h = FindFirstFileA(sz, &fd);
        if (h != INVALID_HANDLE_VALUE) {
            FindClose(h);
            snprintf(sz, sizeof(sz), "gibs\\%s\\%s", f, fd.cFileName);
            k = iSprPng(sz);
            if (k >= 0) aiSet[2] = k;
        }
    }
    snprintf(sz, sizeof(sz), "gibs\\%s\\leg.png", f); aiSet[4] = aiSet[5] = iSprPng(sz);
    snprintf(sz, sizeof(sz), "gibs\\%s\\tail.png", f); aiSet[6] = iSprPng(sz);
    /* clean-room recipe reconstruction: cut exact heads, torsos, limbs, weapons & tail from the
       fighter's own loaded .player file (extracted from Terrordrome_2_10_3.exe) */
    if (aiSet[0] < 0 || aiSet[1] < 0 || aiSet[3] < 0 || aiSet[4] < 0) {
        kgt_character_struct *c = pSlotChar(v);
        if (c) {
            int bYellow = _strnicmp(c->kgtCore.szName, "tall", 4) == 0;
            for (k = 0; k < GIB_RECIPE_COUNT; k++) {
                if (_stricmp(gaGibRecipes[k].szFighter, f) == 0) {
                    int p = gaGibRecipes[k].iPart;
                    int s = iGibFromRecipe(c, &gaGibRecipes[k], bYellow);
                    if (s >= 0 && p >= 0 && p < 7) {
                        if (p == 4) { aiSet[4] = aiSet[5] = s; }
                        else aiSet[p] = s;
                    }
                }
            }
            if (aiSet[2] < 0) aiSet[2] = aiSet[3];
            if (aiSet[3] < 0) aiSet[3] = aiSet[2];
        }
        /* fallback slicer if a custom fighter isn't in the recipe table */
        if (aiSet[0] < 0 || aiSet[1] < 0 || aiSet[3] < 0 || aiSet[4] < 0)
            vGibGenFromChar(v, f, aiSet);
    }
}

static int bGibsFor(kgt_character_struct *vc)
{
    int a[7], v = (int)(vc - &gkgtLoadedCharacter[0]);
    if (_strnicmp(vc->kgtCore.szName, "zmini", 5) == 0)
        return 0;
    vGibParts(v, a);
    return a[0] >= 0 && a[1] >= 0 && a[3] >= 0 && a[4] >= 0;
}

/* where each piece sits on the standing body: x across (facing the winner = +), y up, in 1/100 of
   his height */
static const int gaiGibAt[7][2] = { {0, 90}, {0, 60}, {16, 62}, {-14, 62}, {6, 24}, {-6, 24}, {-18, 40} };

static Gib *pGibAdd(int iSet, int x, int y, int vx, int vy)
{
    Gib *g;
    int w, h;
    if (iSet < 0 || giGibN >= GIB_MAX)
        return NULL;
    g = &gaGib[giGibN++];
    memset(g, 0, sizeof(*g));
    vSprSize(iSet, &w, &h);
    g->iSet = iSet; g->x = x << 8; g->y = y << 8; g->vx = vx; g->vy = vy;
    g->ang = rand() % 256; g->vang = (rand() % 2 ? 1 : -1) * (6 + rand() % 10);
    g->bFlip = giGibDir < 0; g->bLive = 1; g->r = (w < h ? w : h) / 2; g->iChain = -1;
    g->iGy = giGibGy;
    g->w = w; g->h = h;
    return g;
}

/* extra flesh chunks (cut from the zombies, recoloured): arcade_art\sprites\gibs\_chunks\red
   (\yellow for Tall Man) chunk01.png ... */
static void vGibChunks(int n, int x, int y, int iSpread)
{
    static int aiSet[2][24], aiN[2] = { -1, -1 };
    kgt_character_struct *vc = giGibV >= 0 ? pSlotChar(giGibV) : NULL;
    int y2 = vc && _strnicmp(vc->kgtCore.szName, "tall", 4) == 0, k;
    if (aiN[y2] < 0) {
        aiN[y2] = 0;
        for (k = 1; k <= 24; k++) {
            char sz[80];
            int i;
            snprintf(sz, sizeof(sz), "gibs\\_chunks\\%s\\chunk%02d.png", y2 ? "yellow" : "red", k);
            if ((i = iSprPng(sz)) < 0)
                break;
            aiSet[y2][aiN[y2]++] = i;
        }
        /* clean-room fallback: build 8 textured gore chunks sampled from the fighter's own real Blood sprites */
        if (aiN[y2] == 0) {
            BYTE aBloodTex[256][3];
            int nTex = vc ? iGibSampleBloodTex(vc, aBloodTex, y2) : 0;
            for (k = 0; k < 8; k++) {
                unsigned char buf[18 * 18 * 4];
                int w = 11 + (k % 3) * 3, h = 9 + ((k / 2) % 3) * 3, x, y, i;
                char sz[32];
                memset(buf, 0, sizeof(buf));
                for (y = 0; y < h; y++) {
                    for (x = 0; x < w; x++) {
                        int dx = x * 2 - (w - 1), dy = y * 2 - (h - 1);
                        int r2 = dx * dx * 100 / (w * w) + dy * dy * 100 / (h * h);
                        int jag = ((x * 19 + y * 37 + k * 53) & 31) - 14;
                        if (r2 + jag < 92) {
                            unsigned char *d = buf + (y * w + x) * 4;
                            int rim = (r2 + jag > 68) ? 62 : 100;
                            if (nTex > 0) {
                                int ti = (x * 23 + y * 41 + k * 17) % nTex;
                                d[0] = (unsigned char)(aBloodTex[ti][0] * rim / 100);
                                d[1] = (unsigned char)(aBloodTex[ti][1] * rim / 100);
                                d[2] = (unsigned char)(aBloodTex[ti][2] * rim / 100);
                            } else {
                                int shade = (60 + ((x * 13 + y * 7 + k * 19) % 40)) * rim / 100;
                                d[0] = (unsigned char)((y2 ? 200 : 155) * shade / 100);
                                d[1] = (unsigned char)((y2 ? 185 : 18)  * shade / 100);
                                d[2] = (unsigned char)((y2 ? 28  : 16)  * shade / 100);
                            }
                            d[3] = 255;
                        }
                    }
                }
                snprintf(sz, sizeof(sz), "gg_chk:%d:%d", y2, k);
                if ((i = iSprFromRgba(sz, buf, w, h)) >= 0)
                    aiSet[y2][aiN[y2]++] = i;
            }
        }
    }
    for (k = 0; k < n && aiN[y2] > 0; k++) {
        Gib *g = pGibAdd(aiSet[y2][rand() % aiN[y2]], x + rand() % (2 * iSpread + 1) - iSpread,
            y + rand() % (2 * iSpread + 1) - iSpread, (rand() % 2 ? 1 : -1) * (200 + rand() % 1100), -(500 + rand() % 1500));
        if (g) { g->vang = (rand() % 2 ? 1 : -1) * (8 + rand() % 14); g->iPct = 150 + rand() % 50; g->r = g->r * g->iPct / 100; g->bChunk = 1; g->bFlip = rand() % 2; }
    }
}

/* the head lands where it is seen: near where the victim stood, on his far side from the winner
   (not under the winner's feet), and on the screen */
static void vHeadZone(Gib *g, int vx)
{
    int iCamL = giWideFight ? WCAMX - giWideOff : giCameraX;
    int iCamR = iCamL + (giWideFight ? giFbW : 640);
    int lo = vx - giGibDir * 30, hi = vx + giGibDir * 170, t;
    if (lo > hi) { t = lo; lo = hi; hi = t; }
    if (lo < iCamL + 50) lo = iCamL + 50;
    if (hi > iCamR - 50) hi = iCamR - 50;
    if (hi < lo + 40) { lo = vx - 60; hi = vx + 60; }
    g->bZone = 1; g->xLo = lo; g->xHi = hi;
}

/* the body point of piece k (stage px) */
static void vGibPoint(int k, int vx, int *px, int *py)
{
    *px = vx - giGibDir * gaiGibAt[k][0] * giGibH / 100;
    *py = giGibGy - gaiGibAt[k][1] * giGibH / 100;
}

static void vGibTick(void)
{
    int i;
    kgt_character_struct *vc = giGibV >= 0 ? pSlotChar(giGibV) : NULL, *wc = giGibV >= 0 ? pSlotChar(giGibV ^ 1) : NULL;
    if (!giGibN || gkgtGameState.bPaused || iArcadeTickFrozen())
        return;
    giGibBloodT++;
    if (getenv("TD_TEST") && giGibBloodT % 25 == 0)
        for (i = 0; i < giGibN; i++)
            if (gaGib[i].bZone)
                vPlatLog("TEST head live %d rest %d at %d,%d  winner %d", gaGib[i].bLive, gaGib[i].bRest,
                    (gaGib[i].x >> 8) - giCameraX, (gaGib[i].y >> 8) - giCameraY,
                    wc && wc->pkgtoSelf ? (wc->pkgtoSelf->iPosX >> 16) - giCameraX : -1);
    for (i = 0; i < giGibN; i++) {
        Gib *g = &gaGib[i];
        if (!g->bLive || g->bRest)
            continue;
        if (g->iChain >= 0) {
            /* reeled in: faster and faster towards the anchor, gone when it gets there */
            Chain *c = &gaChain[g->iChain];
            int dx = (c->ax << 8) - g->x, dy = (c->ay << 8) - g->y, d, sp;
            if (g->iRelease > 0 && --g->iRelease == 0) {
                /* the hook tears out: the piece drops to the floor, the chain whips back */
                c->bOn = 0;
                g->iChain = -1;
                g->vx = g->vx * 45 / 100; g->vy = g->vy * 45 / 100 - 300;
                continue;
            }
            d = (int)__builtin_sqrt((double)dx * dx + (double)dy * dy);
            sp = (int)__builtin_sqrt((double)g->vx * g->vx + (double)g->vy * g->vy) + 45;
            if (sp > 22 * 256) sp = 22 * 256;
            if (d <= sp + 256) { g->bLive = 0; c->bOn = 0; continue; }
            g->vx = (int)((long long)dx * sp / d); g->vy = (int)((long long)dy * sp / d);
            g->x += g->vx; g->y += g->vy; g->ang += g->vang / 2;
            c->hx = g->x >> 8; c->hy = g->y >> 8;
        } else {
            g->vy += 110;
            g->x += g->vx; g->y += g->vy; g->ang += g->vang;
            if (g->bZone) {
                if ((g->x >> 8) < g->xLo && g->vx < 0) g->vx = -g->vx * 50 / 100;
                if ((g->x >> 8) > g->xHi && g->vx > 0) g->vx = -g->vx * 50 / 100;
                if (g->y < (giCameraY + 30) << 8 && g->vy < 0) g->vy = 0;    /* (not off the top) */
            }
            /* the pieces stay on the screen: they bounce off its visible edges (widescreen-aware) */
            {
                int iCamL = giWideFight ? WCAMX - giWideOff : giCameraX;
                int iCamR = iCamL + (giWideFight ? giFbW : 640);
                if ((g->x >> 8) < iCamL + 24 + g->r / 2 && g->vx < 0) { g->vx = -g->vx * 55 / 100; g->vang = -g->vang; }
                if ((g->x >> 8) > iCamR - 24 - g->r / 2 && g->vx > 0) { g->vx = -g->vx * 55 / 100; g->vang = -g->vang; }
            }
            if (g->bLanding) {
                /* turning to lie flat */
                int d = ((g->iTarget - g->ang + 128) & 255) - 128;
                g->ang += d / 3 + (d > 0) - (d < 0);
                g->vang = 0;
            }
            if (g->bChunk && g->y + (g->r << 8) >= g->iGy << 8 && g->vy > 0) {
                /* a chunk of flesh hits the floor: splat, a glob of gore */
                int pct = g->iPct ? g->iPct : 100;
                g->bSplat = g->bRest = 1;
                g->ang = rand() % 2 ? 0 : 128;
                g->y = (g->iGy - g->h * pct * 55 / 100 / 100 / 2 + 2) << 8;
                g->vx = g->vy = g->vang = 0;
                continue;
            }
            if (g->y + (g->r << 8) >= g->iGy << 8 && g->vy > 0) {
                g->y = (g->iGy - g->r) << 8;
                if (g->bZone && !g->bLanding) {
                    /* the head comes to rest on its side (the nearer side) */
                    int d0 = ((64 - g->ang + 128) & 255) - 128, d1 = ((192 - g->ang + 128) & 255) - 128;
                    g->iTarget = abs(d0) <= abs(d1) ? 64 : 192;
                    g->bLanding = 1;
                }
                if (g->bFlat && !g->bLanding) {
                    /* the long side down: turned so the piece's long axis lies level (the nearer of
                       the two ways round) */
                    int ax = iSprAxis(g->iSet), a0;
                    if (g->bFlip) ax = (128 - ax) & 255;
                    a0 = (-ax) & 255;
                    int d0 = ((a0 - g->ang + 128) & 255) - 128, d1 = ((a0 + 128 - g->ang + 128) & 255) - 128;
                    g->iTarget = (abs(d0) <= abs(d1) ? a0 : a0 + 128) & 255;
                    g->bLanding = 1;
                }
                if (g->vy < 3 * 256) {
                    g->bRest = 1; g->vy = 0; g->vang = 0;
                    if (g->bZone && getenv("TD_TEST"))
                        vPlatLog("TEST head rests at screen x %d (zone %d..%d)", (g->x >> 8) - giCameraX, g->xLo - giCameraX, g->xHi - giCameraX);
                    if (g->bZone) {
                        g->ang = g->iTarget;
                        g->y = (g->iGy - iSprBottom(g->iSet, g->iPct ? g->iPct : 100, g->ang, g->bFlip) + 2) << 8;
                    }
                    if (g->bFlat) {
                        /* lying on the floor: its lowest pixel on the ground line */
                        g->ang = g->iTarget;
                        g->y = (g->iGy - iSprBottom(g->iSet, g->iPct ? g->iPct : 100, g->ang, g->bFlip) + 3) << 8;
                    }
                    continue;
                }
                g->vy = -g->vy * 35 / 100; g->vx = g->vx * 55 / 100; g->vang = g->vang / 2;
            }
        }
        if (vc && wc && vc->pkgtoSelf && wc->pkgtoSelf && (giGibBloodT + i) % 9 == 0)
            vMkBlood(wc->pkgtoSelf, vc->pkgtoSelf, g->x >> 8, g->y >> 8, 1);
    }
}

static void vPx(int x, int y, WORD c)
{
    x += giDrawDX;
    if (x >= giClipL && x < giClipR && y >= 0 && y < 480)
        ((WORD *)gpFrameBits)[y * giFbW + x] = c;
}

/* a chain from the anchor to the hook (stage px): links of 7 px, flat ones 3 px wide with a dark
   hole, edge-on ones a bright line; a hook at the end */
static void vChainDraw(int ax, int ay, int hx, int hy)
{
    int L, s, dx, dy;
    WORD cDark = wColor(5, 5, 6), cMid = wColor(14, 14, 15), cHi = wColor(24, 24, 25);
    ax -= WCAMX; ay -= giCameraY; hx -= WCAMX; hy -= giCameraY;
    dx = hx - ax; dy = hy - ay;
    L = (int)__builtin_sqrt((double)dx * dx + (double)dy * dy);
    if (L < 2)
        return;
    for (s = 0; s <= L; s++) {
        int x = ax + dx * s / L, y = ay + dy * s / L, k;
        int px = -dy * 256 / L, py = dx * 256 / L;          /* across, 1 px (8.8) */
        int ph = (L - s) % 20;                               /* (counted from the hook: it does not crawl) */
        if (x < -6 || x > 646 || y < -6 || y > 486)
            continue;
        if (ph < 11) {
            /* a flat link: an oval ring 5 px across */
            int w = (ph == 0 || ph == 10) ? 1 : (ph == 1 || ph == 9) ? 2 : 3;
            for (k = -w; k <= w; k++) {
                WORD c = (k == -w || k == w) ? cDark : (ph >= 3 && ph <= 7 && k > -w + 1 && k < w - 1) ? cDark
                       : (k < 0 ? cHi : cMid);
                vPx(x + (px * k >> 8), y + (py * k >> 8), c);
            }
        } else {
            /* an edge-on link: a bar */
            vPx(x, y, cHi);
            vPx(x + (px >> 8), y + (py >> 8), cMid);
            vPx(x - (px >> 8), y - (py >> 8), cDark);
        }
    }
    /* the hook: on past the tip, then curving back */
    {
        int ux = dx * 256 / L, uy = dy * 256 / L, px = -uy, py = ux, k;
        for (k = 0; k < 9; k++) {
            int x = hx + (ux * k >> 8), y = hy + (uy * k >> 8);
            vPx(x, y, cHi); vPx(x + (px >> 8), y + (py >> 8), cMid); vPx(x - (px >> 8), y - (py >> 8), cDark);
        }
        for (k = 0; k < 8; k++) {
            int x = hx + (ux * 9 >> 8) + (px * k >> 8) - (ux * k * 2 / 3 >> 8);
            int y = hy + (uy * 9 >> 8) + (py * k >> 8) - (uy * k * 2 / 3 >> 8);
            vPx(x, y, cHi); vPx(x + 1, y, cMid); vPx(x, y + 1, cDark);
        }
    }
}

/* the chains: in front of the fighters */
static void vGibDraw(void)
{
    int i;
    if (!gpFrameBits)
        return;
    for (i = 0; i < giChainN; i++)
        if (gaChain[i].bOn)
            vChainDraw(gaChain[i].ax, gaChain[i].ay, gaChain[i].hx, gaChain[i].hy);
}

/* the pieces: behind the fighters (the winner stands over them), on the floor */
static void vGibDrawPieces(int bFlying)
{
    int i;
    if (!gpFrameBits)
        return;
    int pass;
    for (pass = 0; pass < 2; pass++)        /* (the head last: on top of the rest, always seen) */
    for (i = 0; i < giGibN; i++)
        if (gaGib[i].bLive && (!gaGib[i].bRest && !gaGib[i].bBehind) == !!bFlying && !gaGib[i].bZone == !pass)
        {
            int pct = gaGib[i].iPct ? gaGib[i].iPct : 100;
            if (gaGib[i].bSplat)
                vSprDrawRotXY(gaGib[i].iSet, (gaGib[i].x >> 8) - WCAMX, (gaGib[i].y >> 8) - giCameraY, pct * 140 / 100,
                    pct * 55 / 100, gaGib[i].ang, gaGib[i].bFlip, 256);
            else
                vSprDrawRot(gaGib[i].iSet, (gaGib[i].x >> 8) - WCAMX, (gaGib[i].y >> 8) - giCameraY, pct,
                    gaGib[i].ang, gaGib[i].bFlip, 256);
        }
}

/* the step (offset from the skill's start) that shows image iImg, -1 none */
static int iImgStep(kgt_character_struct *c, int sk, int iImg)
{
    int st, k, end = 160;
    if (sk <= 0 || sk >= c->kgtCore.iActionsCount)
        return -1;
    st = (WORD)c->kgtCore.pSkillsAlloc[sk].shStartingStepIdx;
    for (k = 0; k < end; k++) {
        BYTE *b = (BYTE *)&c->kgtCore.pSkillScriptsAlloc[st + k];
        if (b[0] == 0x0c && (*(WORD *)(b + 3) & 0x1fff) == iImg)
            return k;
    }
    return -1;
}

/* the n-th image step of the skill */
static int iNthImgStep(kgt_character_struct *c, int sk, int n)
{
    int st, k, last = -1;
    if (sk <= 0 || sk >= c->kgtCore.iActionsCount)
        return -1;
    st = (WORD)c->kgtCore.pSkillsAlloc[sk].shStartingStepIdx;
    for (k = 0; k < 250; k++) {
        BYTE *b = (BYTE *)&c->kgtCore.pSkillScriptsAlloc[st + k];
        if (sk + 1 < c->kgtCore.iActionsCount && st + k >= (WORD)c->kgtCore.pSkillsAlloc[sk + 1].shStartingStepIdx
            && (WORD)c->kgtCore.pSkillsAlloc[sk + 1].shStartingStepIdx > st)
            break;
        if (b[0] == 0x0c) {
            last = k;
            if (n-- <= 0)
                return k;
        }
    }
    return last;
}

/* hold the object on that step of the skill (its picture) */
static void vPinStep(kgtEngineObject *o, kgt_character_struct *c, int sk, int iStep)
{
    if (sk <= 0 || iStep < 0)
        return;
    o->iSkillIdx = sk;
    o->iSkillScriptIdx = (WORD)c->kgtCore.pSkillsAlloc[sk].shStartingStepIdx + iStep;
    o->iImageWaitFrames = giCust >= 40 ? 30 : 0;    /* (held: the script must not run on into its own effects) */
    o->iHitJunctionIdx = 0;
}

static void vPinImg(kgtEngineObject *o, kgt_character_struct *c, int sk, int iImg)
{
    vPinStep(o, c, sk, iImgStep(c, sk, iImg));
}

/* the victim reels: his hit pictures, alternating */
static void vVictimReel(kgtEngineObject *vo, kgt_character_struct *vc, int n)
{
    int sk = iFindSkillLike(vc, (const char *const[]){ "Hit    SG Stand", "Hit    WK Stand", NULL });
    vPinStep(vo, vc, sk, iNthImgStep(vc, sk, n));
    vo->iStateFlags = (vo->iStateFlags & ~0xc) | 8;
}

static int iGibFatality(kgt_character_struct *wc)
{
    if (_strnicmp(wc->kgtCore.szName, "leatherface", 11) == 0 && iFindSkill(wc, "Taunt") > 0)
        return 20;
    if (_strnicmp(wc->kgtCore.szName, "pinhead", 7) == 0 && iFindSkill(wc, "Super 1") > 0)
        return 30;
    return 0;
}

static void vGibStart(int iKind, kgt_character_struct *wc, kgtEngineObject *wo, kgt_character_struct *vc, kgtEngineObject *vo)
{
    int v = (int)(vc - &gkgtLoadedCharacter[0]), w = v ^ 1, d, vx;
    giCust = iKind;
    giCustT = 0;
    gbFinisherStarted = 1;
    giFinSkill = -1;
    giFinishTicks = 14 * TICKS;
    giFinishTextTicks = 0;
    giGibN = giChainN = 0;
    giGibV = v;
    giGibH = iStandHeight(vc);
    giGibGy = vo->iGroundY >> 16;
    giGibDir = wo->iPosX < vo->iPosX ? 1 : -1;          /* from the winner towards the victim */
    d = iKind == 20 ? 112 : 200;
    vx = vo->iPosX >> 16;
    if (iKind == 30) {
        /* Pinhead stays where he is: his chains reach anywhere */
        giPinVX = vx;
        giPinX = wo->iPosX >> 16;
        wo->iPosY = wo->iGroundY;
    } else {
    /* both well inside the stage */
    if (vx - giGibDir * d < 60) vx = 60 + giGibDir * d;
    if (vx - giGibDir * d > 1220) vx = 1220 + giGibDir * d;
    if (vx < 60) vx = 60;
    if (vx > 1220) vx = 1220;
    vo->iPosX = vx << 16;
    giPinVX = vx;
    giPinX = vx - giGibDir * d;
    wo->iPosX = giPinX << 16;
    wo->iPosY = wo->iGroundY;
    }
    /* (they already face each other, on the same sides: the facing stays as it is) */
    if (iKind == 20) {
        gszFatName = "CHAINSAW MASSACRE";
        vPlayCharSound(w, "starting chainsaw", 0);
    } else {
        gszFatName = "HARVEST TIME";
        vPlayCharSound(w, "harvest", 0);
    }
}

/* the body comes apart: the pieces fly away from the saw */
static void vSawBurst(kgtEngineObject *wo, kgtEngineObject *vo)
{
    int a[7], k, x, y;
    vGibParts(giGibV, a);
    for (k = 0; k < 7; k++) {
        int vx, vy;
        if (a[k] < 0)
            continue;
        vGibPoint(k, giPinVX, &x, &y);
        vx = giGibDir * (700 + k * 120 + rand() % 500) * (k == 3 ? -1 : 1);   /* (one arm back past him) */
        vy = -(900 + rand() % 900) - (k == 0 ? 900 : 0) + (k >= 4 && k <= 5 ? 500 : 0);
        {
            Gib *g = pGibAdd(a[k], x, y, vx, vy);
            if (g && k) g->bFlat = 1;
            if (g && !k) vHeadZone(g, giPinVX);
        }
    }
    vGibChunks(9, giPinVX, giGibGy - giGibH * 55 / 100, giGibH / 6);
    for (k = 0; k < 3; k++)
        vMkBlood(wo, vo, giPinVX + rand() % 60 - 30, giGibGy - giGibH * (30 + rand() % 50) / 100, 10);
}

static void vSawTick(void)
{
    int v = giFinishSlot, w;
    kgt_character_struct *vc, *wc;
    kgtEngineObject *vo, *wo;
    static const int aiSaw[4] = { 549, 551, 553, 551 };
    if (v < 0) { giCust = 0; return; }
    w = v ^ 1;
    vc = pSlotChar(v); wc = pSlotChar(w);
    if (!vc || !wc || !(vo = vc->pkgtoSelf) || !(wo = wc->pkgtoSelf)) { giCust = 0; return; }
    if (gkgtGameState.bPaused || iArcadeTickFrozen())
        return;
    giCustT++;
    if (giCust < 23) {
        int sk = iFindSkill(wc, "Taunt");
        wo->iPosX = giPinX << 16;
        wo->iStateFlags = (wo->iStateFlags & ~0x1f) | 4;
        if (giCust == 20)
            vPinImg(wo, wc, sk, 559);
        else if (giCust == 21)
            vPinImg(wo, wc, sk, aiSaw[(giCustT / 3) & 3]);
        else
            vPinImg(wo, wc, sk, giCustT < 8 ? 553 : 549);
    }
    switch (giCust) {
    case 20:    /* he revs it up, the victim staggering */
        vo->iPosX = giPinVX << 16;
        vVictimReel(vo, vc, 0);
        if (giCustT == 6)
            vPlayCharSound(w, "chainsaw running", 0);
        if (giCustT >= 22) { giCust = 21; giCustT = 0; }
        break;
    case 21:    /* sawing: blood, the victim shaking on the blade */
        vo->iPosX = (giPinVX + rand() % 5 - 2) << 16;
        vVictimReel(vo, vc, (giCustT / 4) & 1);
        vo->iColorRed = (giCustT / 3) & 1 ? 2 : 0;
        if (giCustT % 4 == 0)
            vMkBlood(wo, vo, giPinVX - giGibDir * 10, giGibGy - giGibH * (40 + rand() % 25) / 100, 8);
        if (giCustT % 3 == 0)
            vMkShake(2, 4);
        if (giCustT % 22 == 1)
            vPlayCharSound(w, "saw_slice|chainsaw 1|chainsaw 2|chainsaw 3", 1);
        if (giCustT % 30 == 15)
            vGibChunks(1, giPinVX - giGibDir * 10, giGibGy - giGibH * 50 / 100, 8);
        if (giCustT == 8 || giCustT == 70 || giCustT == 120)
            vPlayCharSound(v, "scream|aah|hurt|pain", 1);
        if (giCustT >= 150) {
            vo->iColorRed = 0;
            gbBodyGone[v] = 1;
            vSawBurst(wo, vo);
            vMkShake(MK_SHAKE_KO + 3, 40);
            vPlayCharSound(w, "cutting off head|blood", 1);
            vPlayCharSound(v, "blood", 0);
            giCust = 22; giCustT = 0;
        }
        break;
    case 22:    /* the follow-through, then he revs it over the remains */
        if (giCustT == 30)
            vPlayCharSound(w, "chainsaw running", 0);
        if (giCustT >= 80) {
            vForceFatality();
            gbBodyGone[v] = 1;
            giCust = 0;
            {   /* back to the end of his saw-waving taunt */
                int sk = iFindSkill(wc, "Taunt");
                vPinImg(wo, wc, sk, 549);
                wo->iImageWaitFrames = 0;
            }
        }
        break;
    }
}

/* Pinhead's chains: anchors off in the dark, the hooks on the body pieces */
static void vChainsSetup(void)
{
    static const int aiPart[6] = { 0, 2, 3, 1, 4, 5 };
    int k;
    giChainN = 6;
    for (k = 0; k < 6; k++) {
        Chain *c = &gaChain[k];
        int p = aiPart[k], x, y;
        memset(c, 0, sizeof(*c));
        vGibPoint(p, giPinVX, &x, &y);
        c->ox = x - giPinVX; c->oy = y - giGibGy;
        c->hx = x; c->hy = y;
        c->iGib = p;
        c->t0 = k * 27;
        switch (p) {
        case 0: c->ax = x + rand() % 60 - 30; c->ay = y - 420; break;                   /* up */
        case 2: c->ax = x - giGibDir * 430; c->ay = y - 260; break;                     /* up, behind the winner's side */
        case 3: c->ax = x + giGibDir * 430; c->ay = y - 260; break;                     /* up, the far side */
        case 1: c->ax = x + giGibDir * 470; c->ay = y - 40; break;                      /* straight back */
        case 4: c->ax = x - giGibDir * 120; c->ay = y + 300; break;                     /* up through the floor */
        default: c->ax = x + giGibDir * 160; c->ay = y + 300; break;
        }
    }
}

/* a sound of the hooks: Pinhead's own, or the stage's for the Leviathan's stage fatality */
static void vChainSnd(int w, const char *szPin, const char *szStage)
{
    if (gbStageFat)
        vPlayStageSound(szStage);
    else
        vPlayCharSound(w, szPin, 1);
}

static void vChainTick(void)
{
    int v = giFinishSlot, w, k, jx = 0, jy = 0;
    kgt_character_struct *vc, *wc;
    kgtEngineObject *vo, *wo;
    if (v < 0) { giCust = 0; return; }
    w = v ^ 1;
    vc = pSlotChar(v); wc = pSlotChar(w);
    if (!vc || !wc || !(vo = vc->pkgtoSelf) || !(wo = wc->pkgtoSelf)) { giCust = 0; return; }
    if (gkgtGameState.bPaused || iArcadeTickFrozen())
        return;
    giCustT++;
    if (giCust < 32 && !gbStageFat) {
        int sk = iFindSkill(wc, "Super 1");
        static const int aiArm[7] = { 1224, 1225, 1226, 1227, 1228, 1229, 1230 };
        wo->iPosX = giPinX << 16;
        wo->iStateFlags = (wo->iStateFlags & ~0x1f) | 4;
        vPinImg(wo, wc, sk, giCust == 30 && giCustT < 21 ? aiArm[giCustT / 3] : 1231);
    }
    switch (giCust) {
    case 30:    /* he raises his hand; the chains come out of the dark, one by one */
        if (giCustT == 1)
            vChainsSetup();
        vVictimReel(vo, vc, 0);
        vo->iPosX = giPinVX << 16;
        for (k = 0; k < giChainN; k++) {
            Chain *c = &gaChain[k];
            int t = giCustT - 114 - c->t0, tx = giPinVX + c->ox, ty = giGibGy + c->oy;
            if (t < 0)
                continue;
            c->bOn = 1;
            if (t >= 9) {
                c->hx = tx; c->hy = ty;
                if (!c->bHooked) {
                    c->bHooked = 1;
                    vChainSnd(w, "chain sound", "glass");
                    vMkBlood(wo, vo, tx, ty, 6);
                    vMkShake(3, 6);
                    vVictimReel(vo, vc, 1);
                    if (k == 1)
                        vPlayCharSound(v, "scream|aah|hurt|pain", 1);
                }
            } else {
                c->hx = c->ax + (tx - c->ax) * t / 9;
                c->hy = c->ay + (ty - c->ay) * t / 9;
            }
        }
        if (giCustT >= 114 + 135 + 12) { giCust = 31; giCustT = 0; }
        break;
    case 31:    /* all hooked: a beat of stillness (the chains taut, a faint tremble), then the
                   strain builds - he shakes harder and harder - then they pull */
    {
        int amp = giCustT < 140 ? 1 : 1 + (giCustT - 140) / 30;
        if (amp > 5) amp = 5;
        jx = rand() % (2 * amp + 1) - amp; jy = giCustT < 140 ? 0 : rand() % 3 - 1;
        vo->iPosX = (giPinVX + jx) << 16;
        vVictimReel(vo, vc, giCustT < 140 ? 1 : (giCustT / 3) & 1);
        vo->iColorRed = giCustT >= 140 && ((giCustT / 4) & 1) ? 3 : 0;
        for (k = 0; k < giChainN; k++) {
            Chain *c = &gaChain[k];
            int st = giCustT < 140 ? 0 : (giCustT - 140) / 20;
            c->hx = giPinVX + c->ox + jx + (c->ax > giPinVX + c->ox ? 1 : -1) * st;
            c->hy = giGibGy + c->oy + jy + (c->ay > giGibGy + c->oy ? 1 : -1) * st / 2;
        }
        if (giCustT >= 140 && giCustT % 8 == 0) {
            Chain *c = &gaChain[rand() % giChainN];
            vMkBlood(wo, vo, c->hx, c->hy, 5);
        }
        if (giCustT < 140 && giCustT % 10 == 0)
            vMkShake(1, 4);
        if (giCustT >= 140 && giCustT % 4 == 0)
            vMkShake(1 + amp / 2, 5);
        if (giCustT == 30)
            if (!gbStageFat) vPlayCharSound(w, "no more games|hahaha", 1);
        if (giCustT == 160)
            vChainSnd(w, "chain sound", "wall opening");
        if (giCustT == 175)
            vPlayCharSound(v, "scream|aah|hurt|pain", 1);
    }
        if (giCustT >= 305) {
            /* torn apart: each piece goes with its chain */
            int a[7];
            vo->iColorRed = 0;
            gbBodyGone[v] = 1;
            vGibParts(v, a);
            for (k = 0; k < giChainN; k++) {
                Chain *c = &gaChain[k];
                Gib *g = pGibAdd(a[c->iGib], c->hx, c->hy, 0, 0);
                if (g) {
                    int dx = c->ax - c->hx, dy = c->ay - c->hy, d = (int)__builtin_sqrt((double)dx * dx + (double)dy * dy) + 1;
                    g->iChain = k;
                    g->bFlat = c->iGib != 0;
                    if (c->iGib == 0) vHeadZone(g, giPinVX);
                    g->vx = dx * 3 * 256 / d; g->vy = dy * 3 * 256 / d;
                    /* the arms go off with their chains; head, chest and legs tear loose and drop */
                    if (c->iGib == 0) g->iRelease = 12;
                    else if (c->iGib == 2 && a[2] != a[3]) g->iRelease = 7;   /* (the weapon arm drops too) */
                    else if (c->iGib == 1) g->iRelease = 9;
                    else if (c->iGib == 4 || c->iGib == 5) g->iRelease = 5;
                } else
                    c->bOn = 0;
            }
            if (a[6] >= 0)
            {
                Gib *g = pGibAdd(a[6], giPinVX - giGibDir * 20, giGibGy - giGibH * 40 / 100, -giGibDir * 600, -1400);
                if (g) g->bFlat = 1;
            }
            vGibChunks(9, giPinVX, giGibGy - giGibH * 55 / 100, giGibH / 6);
            for (k = 0; k < 3; k++)
                vMkBlood(wo, vo, giPinVX + rand() % 60 - 30, giGibGy - giGibH * (30 + rand() % 50) / 100, 10);
            vMkShake(MK_SHAKE_KO + 3, 40);
            vChainSnd(w, "cutting off head|chain sound", "clock falling");
            vPlayCharSound(v, "blood|aah", 1);
            giCust = 32; giCustT = 0;
        }
        break;
    case 32:
        if (giCustT >= 170) {
            vForceFatality();
            gbBodyGone[v] = 1;
            giCust = 0;
            {   /* his hand comes down */
                int sk = iFindSkill(wc, "Super 1");
                if (!gbStageFat) vPinImg(wo, wc, sk, 1232);
            }
        }
        break;
    }
}


/* ================================================================================================
   ARCADE: the second fatalities of the other fighters (Kick at FATALITY time), one table entry each:
   the winner steps to his distance, winds up on his own pictures, lands his blows (blood, shake,
   sound, a chunk now and then), then the finish: the victim's pieces burst / slump / split ...
   ================================================================================================ */
enum { FIN_BURST, FIN_SLUMP, FIN_SPLIT, FIN_HEADOFF, FIN_HEADGORE, FIN_SPHERE };
typedef struct {
    const char *szChar, *szTitle, *szSkill;
    int aiWind[10], nWind, aiHit[10], nHit, iPer;  /* wind-up pictures (once), blow pictures (looped, iPer ticks each) */
    int iDist;                                     /* winner to victim, px; -1 he stays where he is */
    int iWind, nHits, iGap, iFinDelay;             /* ticks */
    int iFinale, bChunks, iLift, bGreen;
    const char *szStartSnd, *szHitSnd, *szFinSnd, *szEndSnd;
    int iHold; const char *szHoldSnd;              /* after the wind-up: hold the last picture this long, saying this */
} MoveFat;
static const MoveFat gaMoveFat[] = {
    { "Ash", "BOOMSTICK", "shotgun", {514,515,516,517,518,519,520,521}, 8, {522,523,524,525}, 4, 4,
      -1, 50, 1, 10, 0, FIN_BURST, 0, 0, 0, "shotgun_load|reload", "boomstck|shotgun fire|shotgun2", "explosion", "groovy|got_ya",
      110, "wav:byebye.wav" },
    { "Michael", "SHAPE OF EVIL", "grab stab", {417}, 1, {418,419,420,421,422,421,420,419}, 8, 1,
      90, 50, 14, 9, 40, FIN_SLUMP, 1, 0, 0, "myers wizz", "stab", "blood", "angoisse|myers wizz" },
    { "Chucky", "WANNA PLAY?", "combo a1 c", {17,18,19}, 3, {20,21,22,23,24,25,26,27}, 8, 2,
      80, 40, 6, 14, 30, FIN_HEADOFF, 1, 0, 0, "wanna|hi, i'm|hideho", "stab", "cutting off head", "chucky_laugh|ha ha ha" },
    { "Jason Classic", "KI KI KI", "fierce", {329,330,331,332}, 4, {333,334,335,336}, 4, 4,
      115, 70, 1, 10, 0, FIN_HEADOFF, 0, 0, 0, "tshh|tchhh", "cutting off head", "blood", "ta tannn|taaa" },
    { "Undead Jason", "TORN IN HALF", "grabbing", {389,390,1204}, 3, {1205,339,340,341,342}, 5, 6,
      75, 50, 4, 28, 20, FIN_SPLIT, 1, 0, 0, "ch chh a aa", "grab", "cutting off head", "chi chi chi|ch chh" },
    { "Ghostface", "FAVORITE SCARY MOVIE", "grab and stab", {393,394}, 2, {395,396,397,398,399,400,401,402,403}, 9, 2,
      85, 90, 10, 9, 30, FIN_SLUMP, 1, 0, 0, "phone_ring", "stab|knife slash", "blood", "favorite_movie|i like that movie" },
    { "Tall man", "THE SPHERE", "send sphere blades", {513,514,515}, 3, {517}, 1, 6,
      -1, 50, 0, 0, 0, FIN_SPHERE, 0, 0, 0, "your end", "sphere_scie|saw attacks", "flesh", "imperfectflesh|much_better|eheheh" },
    { "Maniac Cop", "RIGHT TO REMAIN SILENT", "calico", {1122,1123,1124,1130,1131,1132}, 6, {1133,1134}, 2, 3,
      190, 60, 3, 22, 6, FIN_HEADGORE, 0, 0, 0, "shotgun_pump|cordeeeell", "pistol_fire|50cal", "blood", "tin tin|counter" },
    { "Herbert", "RE-ANIMATED", "auto boost", {420,421,422,423,424}, 5, {425,426,427,428,427,426}, 6, 5,
      85, 50, 8, 16, 40, FIN_BURST, 1, 0, 1, "seringue|ratio_seringue", "huh|bite", "belly_burst", "yees|new laugh" },
    { "PumpkinHead", "VENGEANCE", "grab finger cut 1", {204,205}, 2, {206,207,208,209}, 4, 6,
      95, 50, 5, 20, 20, FIN_SPLIT, 1, 150, 0, "roar|rrrooar", "grrr", "spine break", "raahaaah|rooorh" },
};
static const MoveFat *gpMF;
static int giSphX, giSphY;

static const MoveFat *pMoveFat(kgt_character_struct *wc)
{
    int i;
    for (i = 0; i < (int)(sizeof(gaMoveFat) / sizeof(gaMoveFat[0])); i++)
        if (_strnicmp(wc->kgtCore.szName, gaMoveFat[i].szChar, strlen(gaMoveFat[i].szChar)) == 0
            && iFindSkill(wc, gaMoveFat[i].szSkill) > 0)
            return &gaMoveFat[i];
    return NULL;
}

static void vMoveFatStart(const MoveFat *m, kgt_character_struct *wc, kgtEngineObject *wo, kgt_character_struct *vc, kgtEngineObject *vo)
{
    int v = (int)(vc - &gkgtLoadedCharacter[0]), w = v ^ 1, vx;
    gpMF = m;
    giCust = 40;
    giCustT = 0;
    gbFinisherStarted = 1;
    giFinSkill = -1;
    giFinishTicks = 16 * TICKS;
    giFinishTextTicks = 0;
    giGibN = giChainN = 0;
    giGibV = v;
    giGibH = iStandHeight(vc);
    giGibGy = vo->iGroundY >> 16;
    giGibDir = wo->iPosX < vo->iPosX ? 1 : -1;
    giLift = 0;
    giSphShow = 0;
    giHeadless = 0;
    vx = vo->iPosX >> 16;
    if (m->iDist < 0) {
        giPinVX = vx;
        giPinX = wo->iPosX >> 16;
    } else {
        int d = m->iDist;
        if (vx - giGibDir * d < 60) vx = 60 + giGibDir * d;
        if (vx - giGibDir * d > 1220) vx = 1220 + giGibDir * d;
        giPinVX = vx;
        giPinX = vx - giGibDir * d;
    }
    vo->iPosX = giPinVX << 16;
    wo->iPosX = giPinX << 16;
    wo->iPosY = wo->iGroundY;
    gszFatName = m->szTitle;
    vPlayCharSound(w, m->szStartSnd, 1);
}

/* the victim comes apart, the MoveFat way */
static void vMoveFinale(const MoveFat *m, kgtEngineObject *wo, kgtEngineObject *vo)
{
    int a[7], k, x, y, top = giGibGy - giLift;
    vGibParts(giGibV, a);
    for (k = 0; k < 7; k++) {
        int vx, vy;
        Gib *g;
        if (a[k] < 0)
            continue;
        if (k == 0 && m->iFinale == FIN_HEADGORE)
            continue;
        vGibPoint(k, giPinVX, &x, &y);
        y -= giLift;
        switch (m->iFinale) {
        case FIN_BURST:
            if (m->bGreen) {            /* (bursting from inside: every way) */
                vx = (rand() % 2 ? 1 : -1) * (300 + rand() % 900);
                vy = -(900 + rand() % 1000);
            } else {                    /* (blown away from the winner) */
                vx = giGibDir * (900 + k * 100 + rand() % 700);
                vy = -(500 + rand() % 700);
            }
            break;
        case FIN_SPLIT:                 /* the top half one way, the legs the other */
            vx = (k <= 3 ? giGibDir : -giGibDir) * (500 + rand() % 500);
            vy = -(700 + rand() % 500);
            break;
        case FIN_HEADOFF:
            if (k == 0) { vx = giGibDir * (200 + rand() % 300); vy = -2000; break; }
            /* fall through: the rest slumps */
        default:                        /* FIN_SLUMP: he falls apart where he stands */
            vx = (rand() % 2 ? 1 : -1) * (100 + rand() % 300);
            vy = -(150 + rand() % 400) - (k == 0 ? 500 : 0);
            break;
        }
        g = pGibAdd(a[k], x, y, vx, vy);
        if (g && k) g->bFlat = 1;
        if (g && !k) vHeadZone(g, giPinVX);
    }
    if (m->iFinale == FIN_HEADGORE) {
        vGibPoint(0, giPinVX, &x, &y);
        vGibChunks(10, x, y, 10);
        for (k = 0; k < 2; k++)
            vMkBlood(wo, vo, x + rand() % 20 - 10, y + rand() % 20 - 10, 5);
    } else
        vGibChunks(m->iFinale == FIN_SLUMP ? 6 : 9, giPinVX, top - giGibH * 55 / 100, giGibH / 6);
    for (k = 0; k < 2; k++)
        vMkBlood(wo, vo, giPinVX + rand() % 60 - 30, top - giGibH * (30 + rand() % 50) / 100, 5);
}

/* the winner's own helpers out of the way (Herbert's Dr. Hill ...) */
static void vKillHelpers(int iSlot, const char *szLike)
{
    int i;
    kgt_character_struct *c = &gkgtLoadedCharacter[iSlot];
    for (i = 0; i < 1024; i++) {
        kgtEngineObject *q = &gkgtEngineObjects[i];
        if (q->iJumpIdx == READ_SCRIPT && q->iPlayerIdx == iSlot && q->iObjectType != PLAYER_ENGINE_OBJECT
            && q != c->pkgtoSelf && q->iSkillIdx > 0 && q->iSkillIdx < c->kgtCore.iActionsCount
            && strstr(c->kgtCore.pSkillsAlloc[q->iSkillIdx].szName, szLike))
            q->iJumpIdx = RESET_IDX;
    }
}

/* the head bursts: gore and blood where it was, and the body goes on without it (the fighter's own
   headless "Head decapitation" fall) */
/* the headless victim plays his headless fall to the end and lies there: whatever the KO, the round
   end or his own script would switch him to (a death fall with the head, Loss ...) is undone */
static void vHeadlessTick(void)
{
    kgt_character_struct *vc;
    kgtEngineObject *vo;
    int st, h;
    if (giHeadSlot < 0 || giHeadless <= 0 || !(vc = pSlotChar(giHeadSlot)) || !(vo = vc->pkgtoSelf))
        return;
    if (gkgtGameState.bPaused || iArcadeTickFrozen())
        return;
    giHeadT++;
    h = iHeadSkill(vc);
    if (h > 0) {
        gpHead = NULL;
        vKillDuplicateHeads(giHeadSlot, h);     /* (no head of his own popping off) */
    }
    if (vo->iSkillIdx == giHeadless)
        return;
    if (giHeadT < 20)
        st = iEntryStep(vc, giHeadless);        /* (switched away at once: start it again) */
    else
        st = iNthImgStep(vc, giHeadless, 999);  /* (it ran out: hold its last picture, lying there) */
    vPinStep(vo, vc, giHeadless, st);
    vo->iImageWaitFrames = giHeadT < 20 ? 0 : 1000;
    vo->iStateFlags = (vo->iStateFlags & ~0xc) | 8;
}

static void vHeadBurst(kgt_character_struct *wc, kgtEngineObject *wo, kgt_character_struct *vc, kgtEngineObject *vo)
{
    int x, y, k, v = (int)(vc - &gkgtLoadedCharacter[0]);
    vGibPoint(0, giPinVX, &x, &y);
    k = giGibN;
    vGibChunks(12, x, y, 12);
    for (; k < giGibN; k++)
        gaGib[k].bBehind = 1;       /* (they fall behind the body, not floating in front of it) */
    for (k = 0; k < 3; k++)
        vMkBlood(wo, vo, x + rand() % 24 - 12, y + rand() % 24 - 12, 6);
    k = iFindSkillLike(vc, (const char *const[]){ "Head decapitation blood", NULL });
    if (k > 0) pSpawnSkillObj(v, k, 0, x, y + 20, giGibDir > 0 ? 0 : 1, 2);
    giHeadless = iFindSkillLike(vc, (const char *const[]){ "Head decapitation", "Head decapitation - axe", "Body Decapited", NULL });
    vForceFatality();               /* (first: the KO would start his own death fall, with the head) */
    if (giHeadless > 0) {
        giHeadSlot = v;
        giHeadT = 0;
        vPinStep(vo, vc, giHeadless, iEntryStep(vc, giHeadless));
        vo->iImageWaitFrames = 0;
        vo->iStateFlags = (vo->iStateFlags & ~0xc) | 8;
    } else {
        /* (no headless pictures of his own: the body falls apart in pieces, no head) */
        int a[7];
        gbBodyGone[v] = 1;
        vGibParts(v, a);
        for (k = 1; k < 7; k++) {
            int px, py;
            Gib *g;
            if (a[k] < 0) continue;
            vGibPoint(k, giPinVX, &px, &py);
            g = pGibAdd(a[k], px, py, (rand() % 2 ? 1 : -1) * (100 + rand() % 300), -(150 + rand() % 400));
            if (g) g->bFlat = 1;
        }
    }
    vMkShake(MK_SHAKE_KO + 3, 40);
    vPlayCharSound(v, "cutting off head|blood", 1);
    (void)wc;
}

static void vMoveFatTick(void)
{
    const MoveFat *m = gpMF;
    int v = giFinishSlot, w, sk, hitsEnd;
    kgt_character_struct *vc, *wc;
    kgtEngineObject *vo, *wo;
    if (v < 0 || !m) { giCust = 0; return; }
    w = v ^ 1;
    vc = pSlotChar(v); wc = pSlotChar(w);
    if (!vc || !wc || !(vo = vc->pkgtoSelf) || !(wo = wc->pkgtoSelf)) { giCust = 0; return; }
    if (gkgtGameState.bPaused || iArcadeTickFrozen())
        return;
    giCustT++;
    sk = iFindSkill(wc, m->szSkill);
    if (giCust == 40 && m->iHold) {
        /* aim ... hold it there, a line ... then the rest runs on as if the wind-up had just ended */
        if (giCustT >= m->iWind && giCustT < m->iWind + m->iHold) {
            wo->iPosX = giPinX << 16;
            wo->iStateFlags = (wo->iStateFlags & ~0x1f) | 4;
            vPinImg(wo, wc, sk, m->aiWind[m->nWind - 1]);
            vVictimReel(vo, vc, 0);
            if (giCustT == m->iWind + 10) {
                if (strncmp(m->szHoldSnd, "wav:", 4) == 0) {
                    if (!bMkPlayWav(m->szHoldSnd + 4))  /* (the player's own: arcade_art\<name>; else a line of the fighter's) */
                        vPlayCharSound(w, "swallow_this", 0);
                }
                else
                    vPlayCharSound(w, m->szHoldSnd, 1);
            }
            return;
        }
    }
    if (m->bGreen)
        vKillHelpers(w, "Hill");
    hitsEnd = m->iWind + (m->nHits > 0 ? (m->nHits - 1) * m->iGap : 0);
    if (giCust == 40) {
        int t = giCustT >= m->iWind + m->iHold ? giCustT - m->iHold : giCustT;
        wo->iPosX = giPinX << 16;
        wo->iStateFlags = (wo->iStateFlags & ~0x1f) | 4;
        if (t < m->iWind)
            vPinImg(wo, wc, sk, m->aiWind[t * m->nWind / (m->iWind > 0 ? m->iWind : 1)]);
        else
            vPinImg(wo, wc, sk, m->aiHit[((t - m->iWind) / m->iPer) % m->nHit]);
        /* the victim: dazed, then jolted by each blow (held up in the air when lifted) */
        vVictimReel(vo, vc, t > m->iWind ? (t / 4) & 1 : 0);
        vo->iPosX = (giPinVX + (t > m->iWind ? rand() % 5 - 2 : 0)) << 16;
        if (m->iLift && t > m->iWind / 2) {
            if (giLift < m->iLift) giLift += 5;
        }
        if (m->bGreen && t > m->iWind) {
            int g = (t - m->iWind) / 6;
            vo->iColorGreen = (g > 1 ? 1 : g) + rand() % 2;
            vo->iColorRed = vo->iColorBlue = -(g > 1 ? 1 : g);
        }
        if (m->iFinale == FIN_SPHERE) {
            /* the sphere: from his hand to the victim's forehead, then it drills */
            int hx = giPinX + giGibDir * 75, hy = giGibGy - giGibH * 55 / 100, fx = giPinVX - giGibDir * 6, fy = giGibGy - giGibH * 88 / 100;
            int f = t - m->iWind;
            if (f >= 0) {
                giSphShow = 1;
                if (f < 24) {
                    giSphX = hx + (fx - hx) * f / 24;
                    giSphY = hy + (fy - hy) * f / 24 - (f * (24 - f)) / 6;
                    if (f == 0) vPlayCharSound(w, "sphere_volante|sphere_01|armement_sphere", 1);
                } else {
                    giSphX = fx + rand() % 3 - 1;
                    giSphY = fy + rand() % 3 - 1;
                    if (f == 24) { vPlayCharSound(w, m->szHitSnd, 1); vPlayCharSound(v, "scream|aah|hurt|pain", 1); vMkShake(4, 10); }
                    if (f % 7 == 0)         /* the blood pumps out of the back of his head */
                        vMkBlood(wo, vo, fx + giGibDir * 22, fy + 4, 1);
                    if (f % 4 == 0) vMkShake(2, 4);
                    if (f % 30 == 10) vPlayCharSound(w, "saw attacks|sphere_scie", 1);
                    if (f >= 24 + 110) {
                        giSphShow = 0;
                        vHeadBurst(wc, wo, vc, vo);
                        giCust = 41; giCustT = 0;
                        return;
                    }
                }
            }
            return;
        }
        if (m->nHits > 0 && t >= m->iWind && t <= hitsEnd && (t - m->iWind) % m->iGap == 0) {
            int hy = giGibGy - giLift - giGibH * (45 + rand() % 25) / 100;
            vMkBlood(wo, vo, giPinVX - giGibDir * 8, hy, m->nHits == 1 ? 8 : 2);
            vMkShake(m->nHits == 1 ? 6 : 3, 6);
            vPlayCharSound(w, m->szHitSnd, 1);
            if (m->bChunks && (rand() % 2))
                vGibChunks(1, giPinVX - giGibDir * 8, hy, 6);
            if ((t - m->iWind) / (m->iGap > 0 ? m->iGap : 1) % 4 == 1)
                vPlayCharSound(v, "scream|aah|hurt|pain", 1);
        }
        if (t >= hitsEnd + m->iFinDelay && m->iFinale == FIN_HEADGORE) {
            vo->iColorRed = vo->iColorGreen = vo->iColorBlue = 0;
            vHeadBurst(wc, wo, vc, vo);
            vPlayCharSound(w, m->szFinSnd, 1);
            giCust = 41; giCustT = 0;
            return;
        }
        if (t >= hitsEnd + m->iFinDelay) {
            vo->iColorRed = vo->iColorGreen = vo->iColorBlue = 0;
            gbBodyGone[v] = 1;
            vMoveFinale(m, wo, vo);
            vMkShake(MK_SHAKE_KO + 3, 40);
            vPlayCharSound(w, m->szFinSnd, 1);
            vPlayCharSound(v, "blood", 0);
            giCust = 41; giCustT = 0;
        }
    } else if (giCust == 41) {
        if (giCustT == 35)
            vPlayCharSound(w, m->szEndSnd, 1);
        if (giCustT >= 80) {
            if (vc->iHealth > 0) vForceFatality();
            if (!giHeadless) gbBodyGone[v] = 1;
            giCust = 0;
        }
    }
    /* lifted victim: no gravity */
    if (giCust == 40 && giLift) {
        vo->iPosY = (giGibGy - giLift) << 16;
        vo->iYMomentum = vo->iXMomentum = 0;
        vo->iYGravity = 0;
    }
}

/* Tall Man's sphere: a chrome ball with a blade ring */
static int bMoveFat(kgt_character_struct *wc) { return pMoveFat(wc) != NULL; }
static void vMoveFatGo(kgt_character_struct *wc, kgtEngineObject *wo, kgt_character_struct *vc, kgtEngineObject *vo)
{
    vMoveFatStart(pMoveFat(wc), wc, wo, vc, vo);
}

static void vSphereDraw(void)
{
    int cx, cy, x, y, r = 9;
    if (!giSphShow || !gpFrameBits)
        return;
    cx = giSphX - WCAMX; cy = giSphY - giCameraY;
    for (y = -r; y <= r; y++)
        for (x = -r; x <= r; x++) {
            int d2 = x * x + y * y, l;
            if (d2 > r * r) continue;
            l = 31 - ((x + 4) * (x + 4) + (y + 4) * (y + 4)) / 9;   /* (lit from the top left) */
            if (l < 6) l = 6;
            if (abs(y) <= 1 && abs(x) >= r - 3) l = 31;                /* (the blade ring) */
            vPx(cx + x, cy + y, wColor(l, l, l));
        }
    for (x = r; x <= r + 4; x++) {          /* two blades */
        vPx(cx + x, cy, wColor(28, 28, 30)); vPx(cx - x, cy, wColor(28, 28, 30));
        vPx(cx + x, cy - 1, wColor(18, 18, 20)); vPx(cx - x, cy - 1, wColor(18, 18, 20));
    }
}

void vArcadeDrawLayer(int iLayer)
{
    static WORD awTab[65536];
    static int iTabPct = -1, iTabMode = -1;
    WORD *p;
    int i;
    /* (the pieces' layers follow the fighters - a fallen body can change its depth - and only keep
       the last ones once the fighters are gone at the end of the match) */
    if (giGibN && giDimLayer >= 0 && giFrontLayer >= 0) {
        giGibBack = giDimLayer;
        giGibFront = giFrontLayer;
    }
    if (iLayer == giGibBack && giGibN)
        vGibDrawPieces(0);      /* (on the floor: behind the fighters) */
    if (iLayer == (giDimLayer >= 0 ? giDimLayer : 0x50))
        vTpTrailDraw();         /* Freddy's Scorpion-style fading teleport ghost trail */
    if (giSphShow && iLayer == giFrontLayer)
        vSphereDraw();
    if (giBees && giBeeOut && iLayer == giFrontLayer)
        vBeeDraw();
    if (iLayer == (giGibFront >= 0 ? giGibFront : giFrontLayer) && (giChainN || giGibN)) {
        vGibDraw();
        vGibDrawPieces(1);      /* (still in the air: in front) */
    }
    if (iLayer == giDimLayer || (giDimLayer < 0 && iLayer == 0x40))
        vBurnDrawPending = 1;
    if (giDimPct <= 0 || iLayer != giDimLayer || !gpFrameBits) {
        if (vBurnDrawPending) { vBurnDrawPending = 0; vBurnDraw(); }
        return;
    }
    if (iTabPct != giDimPct || iTabMode != giScreenMode) {
        int k = 100 - giDimPct;
        iTabPct = giDimPct;
        iTabMode = giScreenMode;
        for (i = 0; i < 65536; i++) {
            int r, g, b;
            if (giScreenMode) { r = i >> 11; g = (i >> 5) & 63; b = i & 31; }
            else { r = (i >> 10) & 31; g = (i >> 5) & 31; b = i & 31; }
            r = r * k / 100; g = g * k / 100; b = b * k / 100;
            /* a little red stays: MK's darkness is blood-tinted */
            awTab[i] = giScreenMode ? (WORD)((r << 11) | (g << 5) | b) : (WORD)((r << 10) | (g << 5) | b);
        }
    }
    p = (WORD *)gpFrameBits;
    for (i = 0; i < giFbW * 480; i++)
        p[i] = awTab[p[i]];
    if (vBurnDrawPending) { vBurnDrawPending = 0; vBurnDraw(); }
}

/* ---- MK uppercut for the fighters whose down + fierce is no uppercut: their best rising attack
   takes its place (name, skill, the step where a leaping one is cut short to fall, 0 = whole) ---- */
static const struct { const char *szChar, *szSkill; int iCut; } gaUpperSub[] = {
    { "Chucky", "Combo A1 C", 26 },             /* the leaping knife slash up */
    { "PumpkinHead", "Combo 1A", 0 },           /* the tail whipped up */
    { "Michael Myers", "Combo A1 C", 0 },       /* the knife swung from the floor up */
    { "Jason Classic", "Air-Launcher", 0 },     /* the axe launcher */
    { "Herbert West", "Shovel Swing", 0 },      /* the shovel swung up */
    { "Ghostface", "Knife Uppercut", 0 },       /* his own knife uppercut */
};
static char gszSubFor[2][64];
static int giSubCf[2], giSubCut[2];

static void vUpperSubTick(int iSlot)
{
    kgt_character_struct *c = pSlotChar(iSlot);
    kgtEngineObject *o;
    int i, k;
    if (!c || !(o = c->pkgtoSelf) || !c->kgtCore.pSkillsAlloc)
        return;
    if (strcmp(gszSubFor[iSlot], c->kgtCore.szName) != 0) {
        snprintf(gszSubFor[iSlot], sizeof(gszSubFor[iSlot]), "%s", c->kgtCore.szName);
        giSubSkill[iSlot] = giSubCf[iSlot] = -1;
        giSubCut[iSlot] = 0;
        gbSubActive[iSlot] = 0;
        for (k = 0; k < (int)(sizeof(gaUpperSub) / sizeof(gaUpperSub[0])); k++)
            if (_stricmp(c->kgtCore.szName, gaUpperSub[k].szChar) == 0) {
                giSubSkill[iSlot] = iFindSkill(c, gaUpperSub[k].szSkill);
                giSubCut[iSlot] = gaUpperSub[k].iCut;
            }
        for (i = 0; i < c->kgtCore.iActionsCount; i++)
            if (_strnicmp(c->kgtCore.pSkillsAlloc[i].szName, "crouch fierce", 13) == 0) {
                giSubCf[iSlot] = i;
                break;
            }
    }
    if (gbSubActive[iSlot] && o->iSkillIdx != giSubSkill[iSlot] && !o->iHitJunctionIdx)
        gbSubActive[iSlot] = 0;
    if (!S.bMkUppercut || giSubSkill[iSlot] <= 0 || giSubCf[iSlot] < 0)
        return;
    if (o->iSkillIdx == giSubCf[iSlot] && !o->iHitJunctionIdx && !gbSubActive[iSlot]) {
        o->iHitJunctionIdx = giSubSkill[iSlot];
        gbSubActive[iSlot] = 1;
    }
    /* a leaping one: cut short after the slash, he drops back down */
    if (gbSubActive[iSlot] && giSubCut[iSlot] && o->iSkillIdx == giSubSkill[iSlot] && !o->iHitJunctionIdx
        && o->iSkillScriptIdx - (WORD)c->kgtCore.pSkillsAlloc[o->iSkillIdx].shStartingStepIdx >= giSubCut[iSlot]) {
        o->iHitJunctionIdx = o->iPosY < o->iGroundY ? c->shSkillIdxFalling : c->shSkillIdxStanding;
        gbSubActive[iSlot] = 0;
    }
}

/* ---- Marvel vs Capcom super jump: down, then up (any up) within a moment, from the ground: the
   jump goes about twice as high ---- */
static int giSjDownAt[2] = {-1000, -1000}, giSjArmed[2], giSjLast[2], gbSjUp[2];
static void vSuperJumpInput(int iSlot, int iInput)
{
    int iNew = iInput & ~giSjLast[iSlot];
    giSjLast[iSlot] = iInput;
    if (iNew & IN_DOWN)
        giSjDownAt[iSlot] = (int)gdwFrame;
    if ((iNew & IN_UP) && (int)gdwFrame - giSjDownAt[iSlot] < 18)
        giSjArmed[iSlot] = 30;          /* the jump's take-off comes a few frames later */
    if (iNew && getenv("TD_TEST")) vPlatLog("TEST sj in slot %d new %x armed %d", iSlot, iNew, giSjArmed[iSlot]);
}

static void vSuperJumpTick(int iSlot)
{
    kgt_character_struct *c = pSlotChar(iSlot);
    kgtEngineObject *o;
    if (!c || !(o = c->pkgtoSelf)) {
        gbSjUp[iSlot] = 0;
        return;
    }
    if (gbSjUp[iSlot] && o->iPosY >= o->iGroundY - 4 * 65536 && o->iYMomentum >= 0)
        gbSjUp[iSlot] = 0;
    if (giSjArmed[iSlot] <= 0)
        return;
    giSjArmed[iSlot]--;
    if (!S.bSuperJump)
        return;
    if (o->iSkillIdx != c->shSkillIdxFrontJump && o->iSkillIdx != c->shSkillIdxBackJump
        && o->iSkillIdx != c->shSkillIdxJumpUp)
        return;
    if (o->iYMomentum < 0 && o->iOpponentDowntimeInFrames <= 0) {
        o->iYMomentum = o->iYMomentum * 145 / 100;      /* ~2.1x the height */
        o->iXMomentum = o->iXMomentum * 125 / 100;
        giSjArmed[iSlot] = 0;
        gbSjUp[iSlot] = 1;
        vPlayCharSound(iSlot, "whip7|whip6|whip|swing", 0);
        if (getenv("TD_TEST"))
            vPlatLog("TEST super jump slot %d ym %d", iSlot, o->iYMomentum);
    }
}

/* engine.c (story camera): 1 = leave the camera where it is.  Once the round is decided (a fighter
   down: KO, fatality) the game's camera would slide over to centre the winner; arcade fighting games
   don't - the winner stays where he won.  (It still follows if he walks off the edge.) */
int iArcadeCamHold(void)
{
    int s, iDown = -1;
    if (!S.bEnabled || !pFindObject(BATTLE_STATE))
        return 0;
    for (s = 0; s < 2; s++)
        if (gkgtLoadedCharacter[s].pkgtoSelf && gkgtLoadedCharacter[s].iHealth <= 0)
            iDown = s;
    if (iDown < 0)
        return 0;
    if (gkgtLoadedCharacter[iDown ^ 1].pkgtoSelf) {
        int x = (gkgtLoadedCharacter[iDown ^ 1].pkgtoSelf->iPosX >> 16) - giCameraX;
        if (x < 40 || x > 600)
            return 0;
    }
    return 1;
}

/* engine.c (versus camera): y of the camera's top.  The game follows the middle of the two; here a
   fighter alone way up (launched, super jump) goes off the top while the camera stays with the one on
   the ground, unless both are up there */
int iArcadeCameraY(int iY0, int iY1, int iCur)
{
    int t = (iY0 + iY1) / 2 - 320, iLow = iY0 > iY1 ? iY0 : iY1;
    /* (a super jump is followed, like Marvel vs Capcom) */
    if (S.bEnabled && t < iLow - 450 && !gbSjUp[0] && !gbSjUp[1])
        t = iLow - 450;
    return (t + iCur) / 2;
}

/* ---- engine.c (vProgressStoryMode, before each step): the arcade ladder in a random order.  Each
   ladder of the story script (the stretches between its jumps / ends) has its fights shuffled once per
   run - opponent and his stage together; the bonus fight (zmini) and anything that is not a plain
   one-opponent fight stay where they are.  The order is kept here and put back each time, since the
   fighter's file (and its script) may be loaded again between fights ---- */
static struct { int iRun; char szName[64]; signed char acStage[100], acChar[100]; int aiFirst[8], aiBonus[8], nSwap; } gLadder = { -1 };

static int bShuffleable(kgtStoryEntry *e)
{
    int k, n = 0;
    if ((e->cStoryType & 0xf) != 1 || e->cStageIdx <= 0)
        return 0;
    for (k = 0; k < 7; k++)
        if (e->kgtStoryEntryCPUs[k].cCharacterIdx)
            n++;
    if (n != 1 || !e->kgtStoryEntryCPUs[0].cCharacterIdx)
        return 0;
    /* only real fighters (the system's character list: flags 3 = story + versus) */
    k = e->kgtStoryEntryCPUs[0].cCharacterIdx - 1;
    return k >= 0 && k < 50 && (gkgtKgtSystem.cCharacterModeFlags[k] & 3) == 3;
}

void vArcadeLadderOrder(void)
{
    kgtStoryEntry *a = gkgtLoadedCharacter[0].kgtStoryEntries;
    int i, j, iFrom;
    if (!S.bEnabled || gkgtGameState.kgtGameMode != GAME_MODE_STORY)
        return;
    /* (testing) ENDING MODE: the first real fight won ends the ladder - the story goes on at the end
       of its stretch, which clears the ladder (CONGRATULATIONS, all clear bonus, initials) */
    if (S.bEndingMode) {
        int iCur = giCurrentStoryStep[giStoryModeSide & 1];
        if (iCur >= 0 && iCur < 100 && bShuffleable(&a[iCur])) {
            for (j = iCur + 1; j < 100; j++) {
                int tt = a[j].cStoryType & 0xf;
                if (tt == 4 || tt == 0)
                    break;
            }
            if (j < 100) {
                vPlatLog("TEST ending mode: step %d -> end at %d", iCur, j);
                giCurrentStoryStep[giStoryModeSide & 1] = j - 1;   /* (the ++ lands on the end) */
            }
        }
    }
    if (gLadder.iRun != giLadderRun || strcmp(gLadder.szName, gkgtLoadedCharacter[0].kgtCore.szName)) {
        gLadder.iRun = giLadderRun;
        snprintf(gLadder.szName, sizeof(gLadder.szName), "%s", gkgtLoadedCharacter[0].kgtCore.szName);
        for (i = 0; i < 100; i++) {
            gLadder.acStage[i] = a[i].cStageIdx;
            gLadder.acChar[i] = a[i].kgtStoryEntryCPUs[0].cCharacterIdx;
        }
        /* Jason Classic's home stage: the alternate Camp Crystal Lake when its file is there */
        {
            int s, c;
            for (s = 0; s < 50; s++)
                if (!_stricmp(gkgtKgtSystem.szStageNames[s], "Camp crystal lake 2"))
                    break;
            if (s < 50 && bFileThere(gkgtKgtSystem.szStageNames[s], ".stage"))
                for (i = 0; i < 100; i++) {
                    c = gLadder.acChar[i] - 1;
                    if (bShuffleable(&a[i]) && c >= 0 && c < 50 && !_stricmp(gkgtKgtSystem.szCharacterNames[c], "Jason Classic"))
                        gLadder.acStage[i] = (signed char)(s + 1);
                }
        }
        /* (testing: the bonus fight - the one-opponent fight against a non-fighter - swapped with the
           first fight of the ladder actually played) */
        gLadder.nSwap = 0;
        if (S.bTestBonusFirst) {
            /* in each stretch of the script (between jumps / ends) */
            int iFirst = -1, iBonus = -1, k;
            for (i = 0; i <= 100; i++) {
                int t = i < 100 ? a[i].cStoryType & 0xf : 0;
                if (i == 100 || t == 3 || t == 4 || (t == 0 && i > 1)) {
                    if (iFirst >= 0 && iBonus >= 0 && gLadder.nSwap < 8) {
                        gLadder.aiFirst[gLadder.nSwap] = iFirst;
                        gLadder.aiBonus[gLadder.nSwap++] = iBonus;
                    }
                    iFirst = iBonus = -1;
                    if (i == 100 || (t == 0 && i > 1))
                        break;
                    continue;
                }
                if (t != 1 || a[i].cStageIdx <= 0 || !a[i].kgtStoryEntryCPUs[0].cCharacterIdx)
                    continue;
                k = a[i].kgtStoryEntryCPUs[0].cCharacterIdx - 1;
                if (bShuffleable(&a[i])) {
                    if (iFirst < 0)
                        iFirst = i;
                } else if (k >= 0 && k < 50 && !(gkgtKgtSystem.cCharacterModeFlags[k] & 2) && i > 1 && iBonus < 0) {
                    iBonus = i;
                }
            }
        }
        /* shuffle each ladder stretch (Fisher-Yates over its plain fights) */
        for (iFrom = 0; iFrom < 100; ) {
            int aiIdx[100], n = 0, t = a[iFrom].cStoryType & 0xf;
            if (t == 0 && iFrom > 0)
                break;
            for (i = iFrom; i < 100; i++) {
                int tt = a[i].cStoryType & 0xf;
                if (i > iFrom && (tt == 3 || tt == 4 || tt == 0))
                    break;
                if (bShuffleable(&a[i]))
                    aiIdx[n++] = i;
            }
            for (j = n - 1; j > 0; j--) {
                int k = rand() % (j + 1), x = aiIdx[j], y = aiIdx[k];
                signed char c = gLadder.acStage[x];
                gLadder.acStage[x] = gLadder.acStage[y]; gLadder.acStage[y] = c;
                c = gLadder.acChar[x];
                gLadder.acChar[x] = gLadder.acChar[y]; gLadder.acChar[y] = c;
            }
            iFrom = i > iFrom ? i : iFrom + 1;
        }
        /* (test: TD_FIRSTOPP=name - that fighter is the first opponent) */
        if (getenv("TD_TEST") && getenv("TD_FIRSTOPP")) {
            int f;
            for (f = 0; f < 100; f++) {
                int g;
                if (!bShuffleable(&a[f]) || (f >= 2 && bShuffleable(&a[f - 2])))
                    continue;           /* (the first fight of each stretch) */
                for (g = f; g < 100; g++) {
                    int k = gLadder.acChar[g] - 1;
                    if (g > f && (a[g].cStoryType & 0xf) != 1 && ((a[g].cStoryType & 0xf) == 3 || (a[g].cStoryType & 0xf) == 4 || (a[g].cStoryType & 0xf) == 0))
                        break;
                    if (!bShuffleable(&a[g]))
                        continue;
                    if (k >= 0 && k < 50 && _strnicmp(gkgtKgtSystem.szCharacterNames[k], getenv("TD_FIRSTOPP"), strlen(getenv("TD_FIRSTOPP"))) == 0) {
                        signed char c = gLadder.acChar[f];
                        gLadder.acChar[f] = gLadder.acChar[g];
                        gLadder.acChar[g] = c;
                        break;
                    }
                }
            }
        }
    }
    if (getenv("TD_TEST")) {
        char sz[1200] = "";
        for (i = 0; i < 100; i++)
            if (bShuffleable(&a[i]))
                sprintf(sz + strlen(sz), "%d:%.6s/%d ", i, gLadder.acChar[i] > 0 ? gkgtKgtSystem.szCharacterNames[gLadder.acChar[i] - 1] : "-", gLadder.acStage[i]);
        vPlatLog("TEST ladder run %d '%s' step %d: %s", giLadderRun, gLadder.szName, giCurrentStoryStep[giStoryModeSide & 1], sz);
    }
    {
        int k, bSkip;
        for (i = 0; i < 100; i++) {
            for (k = 0, bSkip = 0; k < gLadder.nSwap; k++)
                if (i == gLadder.aiFirst[k] || i == gLadder.aiBonus[k])
                    bSkip = 1;
            if (bShuffleable(&a[i]) && !bSkip) {
                a[i].cStageIdx = gLadder.acStage[i];
                a[i].kgtStoryEntryCPUs[0].cCharacterIdx = gLadder.acChar[i];
            }
        }
        for (k = 0; k < gLadder.nSwap; k++) {
            int f = gLadder.aiFirst[k], b = gLadder.aiBonus[k];
            if (bShuffleable(&a[f]) && !bShuffleable(&a[b])) {
                kgtStoryEntry t = a[f];
                a[f] = a[b];
                a[b] = t;
                vPlatLog("test: bonus fight first (story steps %d <-> %d)", f, b);
            }
        }
    }
    vTowerSkip();                       /* CHOOSE YOUR DESTINY: a shorter tower ends early */
}

/* ---- getting up: a CPU who was knocked down blocks for a moment as he rises (MK: the wake-up is
   blockable, no free re-uppercut on the way up) ---- */
static int giWakeGuard[2], gbWasDown[2], gbDownLow[2], giLaunchSkill[2], giUpState[2];
static void vWakeTick(void)
{
    int s;
    for (s = 0; s < 2; s++) {
        kgt_character_struct *c = pSlotChar(s);
        kgtEngineObject *o;
        const char *n;
        char low[40];
        int i, bDown;
        if (giWakeGuard[s] > 0) giWakeGuard[s]--;
        if (!c || !(o = c->pkgtoSelf) || o->iSkillIdx < 0 || o->iSkillIdx >= c->kgtCore.iActionsCount) {
            gbWasDown[s] = 0;
            continue;
        }
        n = c->kgtCore.pSkillsAlloc[o->iSkillIdx].szName;
        for (i = 0; i < 39 && n[i]; i++) low[i] = (char)tolower((unsigned char)n[i]);
        low[i] = 0;
        bDown = strstr(low, "fall") || strstr(low, "lay") || strstr(low, "get up") || strstr(low, "getup")
            || strstr(low, "send up") || strstr(low, "fly away");
        if (gbWasDown[s] && !bDown)
            giWakeGuard[s] = 45;
        gbWasDown[s] = bDown;
        gbDownLow[s] = bDown && o->iPosY >= o->iGroundY - 24 * 65536;   /* lying / getting up */
        /* back on his feet (free, on the ground): launch protection over */
        if (gbLaunched[s] && ++giLaunchSkill[s] > 8 && !bDown && !o->iHitJunctionIdx
            && o->iPosY >= o->iGroundY - 4 * 65536 && (o->iStateFlags & 0xc) != 8)
            gbLaunched[s] = 0;
        if (gbLaunched[s] && giLaunchSkill[s] > 6 * TICKS)
            gbLaunched[s] = 0;          /* (safety) */
        if (!gbLaunched[s])
            giLaunchSkill[s] = 0;
        /* MK: a whiffed or blocked uppercut leaves him open: extra recovery when its attack frames end
           without connecting */
        {
            int bUp = bIsUppercut(o), bAct = 0, k;
            for (k = 0; k < 20; k++)
                if (o->pAttackBoxes[k] && ((BYTE *)o->pAttackBoxes[k])[12])
                    bAct = 1;
            if (!bUp) {
                giUpState[s] = 0;
            } else {
                if (giUpState[s] == 0) { giUpState[s] = 1; gbUpLanded[s] = 0; }
                if (bAct && giUpState[s] == 1) giUpState[s] = 2;
                if (!bAct && giUpState[s] == 2) {
                    giUpState[s] = 3;
                    if (!gbUpLanded[s] && S.bMkUppercut)
                        o->iOpponentDowntimeInFrames += 22;
                }
            }
        }
    }
}

int iArcadeWakeGuard(int iSlot)
{
    return S.bEnabled && iSlot >= 0 && iSlot < 2 && (giWakeGuard[iSlot] > 0 || gbWasDown[iSlot]);
}

/* battle.c: this fighter can't be hit now (launched by an uppercut until he is up again; lying on
   the ground or getting up) */
int iArcadeInvulnerable(kgtEngineObject *pObj)
{
    int s;
    if (!S.bEnabled || !S.bMkUppercut || !pObj || pObj->iObjectType != PLAYER_ENGINE_OBJECT)
        return 0;
    s = pObj->iPlayerIdx;
    if (s < 0 || s > 1)
        return 0;
    if (giCust || gbBodyGone[s])
        return 1;
    if (giZInvul > 0 && bBonusFight() && !gbBonusOver && _stricmp(gkgtLoadedCharacter[s].kgtCore.szName, "zmini") != 0)
        return 1;
    if (giFinishSlot >= 0)
        return 0;
    return gbLaunched[s] || gbDownLow[s];
}

/* ================================================================================================
   Custom fatalities (kick at FINISH HIM).  Freddy: "the worm" - his dream worm bursts out of the
   ground under the victim, swallows him, chews (blood everywhere), spits the head out and sinks back
   leaving a pool of blood.  Built from Freddy's own worm (his super) and the victim's own head /
   blood animations.
   ================================================================================================ */
static int iFindSkillLike(kgt_character_struct *c, const char *const *aszNames)
{
    int k, i;
    for (k = 0; aszNames[k]; k++)
        for (i = 0; i < c->kgtCore.iActionsCount; i++)
            if (_stricmp(c->kgtCore.pSkillsAlloc[i].szName, aszNames[k]) == 0)
                return i;
    return -1;
}

static int bCustomFatality(kgt_character_struct *c)
{
    return bIsFreddy(c) && iFindSkill(c, "Worm out") > 0 && iFindSkill(c, "Worm in") > 0;
}

static kgtEngineObject *pSpawnSkillObj(int iSlot, int iSkill, int iStep, int x, int y, int bFlip, int iDepthAdd)
{
    kgtEngineObject *pRef = gkgtLoadedCharacter[iSlot].pkgtoSelf, *p;
    int iDepth = pRef->iDepth + iDepthAdd;
    if (iDepth > 0x7f) iDepth = 0x7f;
    if (iDepth < 10) iDepth = 10;
    p = kgtoNewEngineObject(READ_SCRIPT, iDepth, x << 16, y << 16);
    if (!p)
        return NULL;
    p->iObjectType = STORY_ENGINE_OBJECT;
    p->iPlayerIdx = iSlot;
    p->iPlayerLookingRight = bFlip;
    p->iLine = pRef->iLine;
    p->iSkillIdx = iSkill;
    p->iSkillScriptIdx = (WORD)gkgtLoadedCharacter[iSlot].kgtCore.pSkillsAlloc[iSkill].shStartingStepIdx + iStep;
    p->iFlags |= 0x40000000;
    return p;
}

static int giWormX, giWormFlip, giWormDir, giWormHead;

/* the fighter's flying head skill ("Head", "freddy-head", ...) */
static int iHeadSkill(kgt_character_struct *c)
{
    return iFindSkillLike(c, (const char *const[]){ "Head", "freddy-head", "tallman-head", "Head_Ash", NULL });
}

static void vCustomStart(kgt_character_struct *wc, kgtEngineObject *wo, kgt_character_struct *vc, kgtEngineObject *vo)
{
    giCust = 1;
    giCustT = 0;
    giLift = 0;
    gpWorm = gpHead = NULL;
    gbFinisherStarted = 1;
    giFinSkill = -1;
    giFinishTicks = 14 * TICKS;
    giFinishTextTicks = 0;
    giWormDir = wo->iPosX < vo->iPosX ? 1 : -1;
    /* the victim (and the worm behind him) well inside the stage */
    {
        int vx = vo->iPosX >> 16;
        if (vx + giWormDir * 140 > 1180) vx = 1180 - giWormDir * 140;
        if (vx + giWormDir * 140 < 100) vx = 100 - giWormDir * 140;
        vo->iPosX = vx << 16;
    }
    giWormFlip = giWormDir < 0 ? 0 : 1;         /* (it faces back where Freddy stood) */
    giWormX = (vo->iPosX >> 16) + giWormDir * 80;
    giGibN = giChainN = 0;
    giGibV = (int)(vc - &gkgtLoadedCharacter[0]);
    giGibH = iStandHeight(vc);
    giGibGy = vo->iGroundY >> 16;
    giGibDir = giWormDir;
    gszFatName = "THE WORM";
    /* 1: Freddy teleports away */
    vPlayCharSound((int)(wc - &gkgtLoadedCharacter[0]), "teleport", 0);
    vPlayCharSound((int)(wc - &gkgtLoadedCharacter[0]), "laugh", 1);
    (void)vc;
}

static void vKillDuplicateHeads(int v, int h)
{
    int i;
    for (i = 0; i < 1024; i++) {
        kgtEngineObject *q = &gkgtEngineObjects[i];
        if (q->iJumpIdx == READ_SCRIPT && q != gpHead && q->iPlayerIdx == v && q->iObjectType != PLAYER_ENGINE_OBJECT
            && q->iSkillIdx == h)
            q->iJumpIdx = RESET_IDX;
    }
}

static void vCustomTick(void)
{
    int v = giFinishSlot, w, iWormOut, iWormIn, st = -1, gy;
    kgt_character_struct *vc, *wc;
    kgtEngineObject *vo, *wo;
    if (v < 0) {
        giCust = 0;
        return;
    }
    w = v ^ 1;
    vc = pSlotChar(v);
    wc = pSlotChar(w);
    if (!vc || !wc || !(vo = vc->pkgtoSelf) || !(wo = wc->pkgtoSelf)) {
        giCust = 0;
        return;
    }
    if (gkgtGameState.bPaused || iArcadeTickFrozen())
        return;
    giCustT++;
    gy = vo->iGroundY >> 16;
    iWormOut = iFindSkill(wc, "Worm out");
    iWormIn = iFindSkill(wc, "Worm in");
    if (gpWorm && gpWorm->iJumpIdx == READ_SCRIPT && (gpWorm->iSkillIdx == iWormOut || gpWorm->iSkillIdx == iWormIn))
        st = gpWorm->iSkillScriptIdx - (WORD)wc->kgtCore.pSkillsAlloc[gpWorm->iSkillIdx].shStartingStepIdx;
    else
        gpWorm = NULL;
    if (getenv("TD_TEST") && (giCustT % 10) == 0)
        vPlatLog("CUST %d t%d st%d lift%d V'%s'", giCust, giCustT, st, giLift, vc->kgtCore.pSkillsAlloc[vo->iSkillIdx].szName);

    switch (giCust) {
    case 1:     /* Freddy fades out (teleport) */
        wo->iColorBlendtype = 4;
        wo->iColorAlpha = 32 - giCustT * 32 / 24;
        if (giCustT >= 24) {
            wo->iColorAlpha = 0;
            gbWinHidden[w] = 1;
            giCust = 2;
            giCustT = 0;
        }
        break;
    case 2:     /* the ground rumbles: something is coming up */
        if (giCustT == 1)
            vMkShake(4, 90);
        if (giCustT == 50)
            vMkShake(7, 50);
        if (giCustT % 25 == 5) {
            int d = iFindSkill(wc, "Dust");
            if (d > 0)
                pSpawnSkillObj(w, d, 0, (vo->iPosX >> 16) + rand() % 80 - 40, gy, rand() % 2, 2);
        }
        if (giCustT == 30)
            vPlayCharSound(v, "hurt|aah|ooh|ugh", 1);
        if (giCustT >= 95) {
            /* 3: the worm crashes up through the floor behind him */
            gpWorm = pSpawnSkillObj(w, iWormOut, 0, giWormX, gy, giWormFlip, 1);
            vMkShake(MK_SHAKE_KO + 2, 30);
            {
                int k = iFindSkillLike(vc, (const char *const[]){ "Carried away", "Attracted", "Feet_Stuck", NULL });
                if (k > 0)
                    vo->iHitJunctionIdx = k;
            }
            vo->iStateFlags = (vo->iStateFlags & ~0xc) | 8;
            vPlayCharSound(v, "scream|aah|hurt|pain", 1);
            giCust = 3;
            giCustT = 0;
        }
        break;
    case 3:     /* lifted on the worm's head, as high as it goes */
        if (giLift < 185)
            giLift += 6;
        if (giCustT % 5 == 0)
            vMkBlood(wo, vo, vo->iPosX >> 16, gy - giLift - 100, 6);
        if (gpWorm && st >= 36) {
            /* tall: it holds him up there, shaking him */
            giCust = 4;
            giCustT = 0;
        }
        if (!gpWorm && giCustT > 120) {
            giCust = 4;
            giCustT = 0;
        }
        break;
    case 4:
        if (gpWorm) {
            int stc = ((giCustT / 7) & 1) ? 44 : 42;
            gpWorm->iSkillIdx = iWormIn;
            gpWorm->iSkillScriptIdx = (WORD)wc->kgtCore.pSkillsAlloc[iWormIn].shStartingStepIdx + stc;
            gpWorm->iImageWaitFrames = 0;
        }
        if (giLift < 185)
            giLift += 6;
        if (giCustT % 4 == 0)
            vMkShake(3, 6);
        if (giCustT == 20)
            vPlayCharSound(v, "scream|aah|hurt|pain", 1);
        if (giCustT >= 55) {
            /* he bursts up there: the pieces rain down */
            int a[7], k, vx = vo->iPosX >> 16;
            gbBodyGone[v] = 1;
            vGibParts(v, a);
            for (k = 0; k < 7; k++) {
                int x, y;
                Gib *g;
                if (a[k] < 0)
                    continue;
                vGibPoint(k, vx, &x, &y);
                y -= giLift;
                g = pGibAdd(a[k], x, y, (rand() % 2 ? 1 : -1) * (250 + rand() % 800), -(400 + rand() % 900) - (k == 0 ? 400 : 0));
                if (g && k) g->bFlat = 1;
                if (g && !k) vHeadZone(g, vx);
            }
            vGibChunks(9, vx, gy - giLift - giGibH * 55 / 100, giGibH / 6);
            for (k = 0; k < 3; k++)
                vMkBlood(wo, vo, vx + rand() % 60 - 30, gy - giLift - giGibH * (30 + rand() % 50) / 100, 10);
            vMkShake(MK_SHAKE_KO + 3, 40);
            vPlayCharSound(w, "explosion", 0);
            vPlayCharSound(v, "blood", 0);
            vPlayCharSound(w, "laugh", 1);
            giCust = 5;
            giCustT = 0;
        }
        break;
    case 5:     /* the worm sinks back, it rains blood; Freddy comes back */
        if (giCustT == 1 && gpWorm) {
            gpWorm->iSkillIdx = iWormIn;
            gpWorm->iSkillScriptIdx = (WORD)wc->kgtCore.pSkillsAlloc[iWormIn].shStartingStepIdx + 44;
            gpWorm->iImageWaitFrames = 0;
        }
        if (giCustT == 15 || giCustT == 40 || giCustT == 65) {
            int b = iFindSkillLike(vc, (const char *const[]){ "Blood Up", "blood Up", NULL });
            if (b > 0) {
                pSpawnSkillObj(v, b, 0, giWormX - 40 + rand() % 30, gy, 0, 2);
                pSpawnSkillObj(v, b, 0, giWormX + 40 - rand() % 30, gy, 1, 2);
            }
        }
        if (giCustT == 90) {
            /* Freddy teleports back in, a little way off */
            int x = (vo->iPosX >> 16) - giWormDir * 230;
            if (x < 60) x = 60;
            if (x > 1220) x = 1220;
            wo->iPosX = x << 16;
            wo->iPosY = wo->iGroundY;
            gbWinHidden[w] = 0;
            vPlayCharSound(w, "teleport", 0);
        }
        if (giCustT > 90 && giCustT <= 114) {
            wo->iColorBlendtype = 4;
            wo->iColorAlpha = (giCustT - 90) * 32 / 24;
        }
        if (giCustT == 115) {
            wo->iColorAlpha = 32;
            wo->iColorBlendtype = 0;
            giCust = 0;
            vForceFatality();
            gbBodyGone[v] = 1;
        }
        break;
    }
    /* the victim held up on the worm (no gravity, no landing) */
    if (giCust >= 3 && giCust <= 4) {
        vo->iPosY = (gy - giLift) << 16;
        vo->iYMomentum = vo->iXMomentum = 0;
        vo->iYGravity = 0;
        if (giCust == 4)
            vo->iPosX += ((giCustT & 2) ? 2 : -2) << 16;
    }
}

/* main.c (drawing): this object is not drawn (a swallowed fighter) */
/* motion smoothing (main.c): on, and no test run that fast-forwards (TD_SMOOTH=0 / 1 overrides, test) */
int iArcadeQaFast(void);
int iArcadeSmooth(void)
{
    static int iTest = -2;
    if (iTest == -2)
        iTest = getenv("TD_TEST") && getenv("TD_SMOOTH") ? atoi(getenv("TD_SMOOTH")) : -1;
    if (iArcadeQaFast() > 1)
        return 0;
    return iTest >= 0 ? iTest : (S.bEnabled && gbInit && S.bSmooth);
}

/* the title, high score and name entry screens: the frame is wiped first (the game's title picture does
   not cover all of it; without the title video the arcade texts drawn before would stay) */
int iArcadeClearFirst(void)
{
    return S.bEnabled && gbInit && (giPhase == PH_BOOT || giPhase == PH_ATTRACT || giPhase == PH_ENTRY);
}

int iArcadeHideObj(kgtEngineObject *p)
{
    if (p && p->iObjectType == PLAYER_ENGINE_OBJECT && p->iPlayerIdx >= 0 && p->iPlayerIdx < 2
        && gbWinHidden[p->iPlayerIdx] && gkgtLoadedCharacter[p->iPlayerIdx].pkgtoSelf == p)
        return 1;
    /* objects already ended (RESET_IDX, cleared next frame) aren't drawn: at a story step their
       character slot may already hold the next fighter (his images in the old stage for a frame) */
    if (p && p->iJumpIdx == RESET_IDX && S.bEnabled)
        return 1;
    /* ARCADE: optional stage vignette removal (keeps the script running so stage music still plays) */
    if (p && p->iObjectType == STAGE_ENGINE_OBJECT && S.bEnabled && !S.bVignette
        && gkgtLoadedStage.kgtCore.pSkillsAlloc && p->iSkillIdx >= 0 && p->iSkillIdx < gkgtLoadedStage.kgtCore.iActionsCount) {
        const char *sn = gkgtLoadedStage.kgtCore.pSkillsAlloc[p->iSkillIdx].szName;
        if (_stricmp(sn, "Framing") == 0 || _stricmp(sn, "frame") == 0)
            return 1;
    }
    /* ARCADE: hide the original "Version 2.10.3" stamp on the title screen */
    if (p && p->iObjectType == DEMO_ENGINE_OBJECT && S.bEnabled
        && gkgtLoadedDemo.kgtCore.pSkillsAlloc && p->iSkillIdx >= 0 && p->iSkillIdx < gkgtLoadedDemo.kgtCore.iActionsCount) {
        if (_stricmp(gkgtLoadedDemo.kgtCore.pSkillsAlloc[p->iSkillIdx].szName, "Version") == 0)
            return 1;
    }
    return p && p->iObjectType == PLAYER_ENGINE_OBJECT && p->iPlayerIdx >= 0 && p->iPlayerIdx < 2
        && gbBodyGone[p->iPlayerIdx] && gkgtLoadedCharacter[p->iPlayerIdx].pkgtoSelf == p;
}

/* crash.c: the game state for the crash report */
void vArcadeCrashState(FILE *f)
{
    int s;
    fprintf(f, "phase %d frame %u mode %d game state %d round %d of %d, story step %d/%d\n", giPhase, gdwFrame,
        (int)gkgtGameState.kgtGameMode, gkgtGameState.iGameStateNumber, gkgtGameState.iCurrentRound,
        gkgtGameState.iRoundsAmount, giCurrentStoryStep[0], giCurrentStoryStep[1]);
    fprintf(f, "finish slot %d ready %d started %d intro %d custom %d/%d choice %d\n", giFinishSlot, giFinishReady,
        gbFinisherStarted, giFatIntro, giCust, giCustT, giFinChoice);
    for (s = 0; s < 2; s++) {
        kgt_character_struct *c = &gkgtLoadedCharacter[s];
        kgtEngineObject *o = c->pkgtoSelf;
        fprintf(f, "slot %d '%s' life %d/%d cpu %d", s, c->kgtCore.szName, c->iHealth, c->iLifeMax, c->bCpuControlled);
        if (o && c->kgtCore.pSkillsAlloc && o->iSkillIdx >= 0 && o->iSkillIdx < c->kgtCore.iActionsCount)
            fprintf(f, " skill %d '%s' step %d x %d y %d", o->iSkillIdx, c->kgtCore.pSkillsAlloc[o->iSkillIdx].szName,
                o->iSkillScriptIdx - (WORD)c->kgtCore.pSkillsAlloc[o->iSkillIdx].shStartingStepIdx, o->iPosX >> 16, o->iPosY >> 16);
        fprintf(f, "\n");
    }
    {
        int n = 0, i;
        for (i = 0; i < 1024; i++)
            if (gkgtEngineObjects[i].iJumpIdx)
                n++;
        fprintf(f, "objects in use %d of 1024\n", n);
    }
}

/* battle.c (V steps): is this object one of a fighter's blood sprays (its colour check) */
int iArcadeBloodOwnId(kgtEngineObject *p)
{
    kgt_character_struct *c;
    const char *n;
    char low[40];
    int i;
    if (!S.bEnabled || !p || p->iObjectType == PLAYER_ENGINE_OBJECT || p->iPlayerIdx < 0 || p->iPlayerIdx > 1)
        return 0;
    c = &gkgtLoadedCharacter[p->iPlayerIdx];
    if (!c->kgtCore.pSkillsAlloc || p->iSkillIdx < 0 || p->iSkillIdx >= c->kgtCore.iActionsCount)
        return 0;
    n = c->kgtCore.pSkillsAlloc[p->iSkillIdx].szName;
    for (i = 0; i < 39 && n[i]; i++) low[i] = (char)tolower((unsigned char)n[i]);
    low[i] = 0;
    if (!strstr(low, "blood") && !strstr(low, "puddle"))
        return 0;
    /* whose blood: sprays spawned by the fighter's own hit reactions / death (or ours, for the victim)
       are his; the hit sparks his attacks spawn (GREATEST BLOOD ...) are the opponent's */
    {
        /* the bleeder: the FINISH HIM / dead / gone fighter, else the one hit last (a hit reaction ends
           long before its blood stops flying, so the state alone mixed the colours), else by state */
        int me = p->iPlayerIdx, op = me ^ 1, b = -1;
        kgtEngineObject *o = c->pkgtoSelf;
        if (giFinishSlot >= 0 && giFinishSlot < 2)
            b = giFinishSlot;
        else if (gkgtLoadedCharacter[me].iHealth <= 0 || gbBodyGone[me])
            b = me;
        else if (gkgtLoadedCharacter[op].iHealth <= 0 || gbBodyGone[op])
            b = op;
        else if ((gdwBledAt[0] || gdwBledAt[1]) && gdwFrame - (gdwBledAt[0] > gdwBledAt[1] ? gdwBledAt[0] : gdwBledAt[1]) < 400)
            b = gdwBledAt[0] > gdwBledAt[1] ? 0 : 1;
        else
            b = (!o || (o->iStateFlags & 0xc) == 8) ? me : op;
        c = &gkgtLoadedCharacter[b];
    }
    /* 1 + the id the colour checks look for: Tall Man 8 (yellow), Undead Jason 11, others 0 */
    for (i = 0; i < 39 && c->kgtCore.szName[i]; i++) low[i] = (char)tolower((unsigned char)c->kgtCore.szName[i]);
    low[i] = 0;
    if (strstr(low, "tall"))
        return 1 + 8;
    if (strstr(low, "undead"))
        return 1 + 11;
    return 1;
}

/* ================================================================================================
   The zombie bonus stage (the fight against "zmini"), Street Fighter II bonus style: a time limit,
   every zombie hit is a kill (it flies away and dies), points per kill, it can't be lost.
   ================================================================================================ */
#define BONUS_SECONDS 40
#define PTS_ZOMBIE 1000
static kgtEngineObject *gpBonusBattle;
static int giBonusTime, giZKills, giZBanner, giZPts, giZLastHp = -1;
static struct { kgtEngineObject *p; int vx, vy, t; } gaZFly[32];

static int iZminiSlot(void)
{
    int s;
    for (s = 0; s < 2; s++)
        if (gkgtLoadedCharacter[s].kgtCore.pSkillsAlloc && _stricmp(gkgtLoadedCharacter[s].kgtCore.szName, "zmini") == 0)
            return s;
    return -1;
}

static int bBonusFight(void)
{
    return S.bEnabled && gpMkBattle && gkgtGameState.kgtGameMode == GAME_MODE_STORY && !gbDemoFight && iZminiSlot() >= 0;
}

static int bIsZombie(kgtEngineObject *o, int z)
{
    const char *n;
    if (o->iPlayerIdx != z || o->iObjectType == PLAYER_ENGINE_OBJECT || o->iSkillIdx <= 0
        || o->iSkillIdx >= gkgtLoadedCharacter[z].kgtCore.iActionsCount)
        return 0;
    n = gkgtLoadedCharacter[z].kgtCore.pSkillsAlloc[o->iSkillIdx].szName;
    return _strnicmp(n, "zombie", 6) == 0 && _strnicmp(n, "zombie die", 10) != 0 && _strnicmp(n, "zombie spawns", 13) != 0
        && _strnicmp(n, "zombie ds", 9) != 0;
}

int iArcadeBonusClash(kgtEngineObject *a, kgtEngineObject *b, int iPowA, int iPowB)
{
    int z, k, iDie, iSide;
    kgtEngineObject *pZ, *pHit;
    if (!bBonusFight() || gbBonusOver)
        return 0;
    z = iZminiSlot();
    if (bIsZombie(a, z) && b->iPlayerIdx == (z ^ 1) && iPowB > 0) { pZ = a; pHit = b; }
    else if (bIsZombie(b, z) && a->iPlayerIdx == (z ^ 1) && iPowA > 0) { pZ = b; pHit = a; }
    else return 0;
    iDie = iFindSkill(&gkgtLoadedCharacter[z], "zombie die");
    if (iDie <= 0)
        return 0;
    /* dead: its death animation (it keeps the spawner's count), flying away from the hit */
    pZ->iHitJunctionIdx = iDie;
    vMemzero(pZ->pAttackBoxes, sizeof(pZ->pAttackBoxes));
    for (k = 0; k < 32 && gaZFly[k].p; k++)
        ;
    if (k < 32) {
        int dir = pZ->iPosX >= pHit->iPosX ? 1 : -1;
        gaZFly[k].p = pZ;
        gaZFly[k].t = 0;
        if (S.bMkUppercut && bIsUppercut(pHit)) {
            /* the MK uppercut: way up, spinning off */
            gaZFly[k].vx = dir * (3 + rand() % 2) * 65536;
            gaZFly[k].vy = -(17 + rand() % 3) * 65536;   /* (~240-300 px up) */
            if (getenv("TD_TEST")) vPlatLog("TEST zombie uppercut-launched");
            vMkShake(MK_SHAKE_KO + 2, 24);
            vPlayCharSound(pHit->iPlayerIdx, "loud_charger|charger_smash|impact punch|impact|smash|punch", 0);
            vMkBlood(pHit, gkgtLoadedCharacter[z ^ 1].pkgtoSelf, pZ->iPosX >> 16, (pZ->iPosY >> 16) - 120, 20);
        } else {
            gaZFly[k].vx = dir * (6 + rand() % 4) * 65536;
            gaZFly[k].vy = -(9 + rand() % 5) * 65536;
        }
    }
    /* the hit: blood, a short freeze, a thump */
    vMkBlood(pHit, gkgtLoadedCharacter[z ^ 1].pkgtoSelf, pZ->iPosX >> 16, (pZ->iPosY >> 16) - 90, 10);
    if (pHit->iObjectType == PLAYER_ENGINE_OBJECT && pHit->iOpponentDowntimeInFrames < 5)
        pHit->iOpponentDowntimeInFrames = 5;
    vMkShake(2, 8);
    giZKills++;
    iSide = iScoreSide(z ^ 1);
    vAddScore(iSide, PTS_ZOMBIE);
    return 1;
}

static void vBonusTick(kgtEngineObject *pBattle)
{
    int k, z;
    if (pBattle != gpBonusBattle) {
        gpBonusBattle = pBattle;
        giBonusTime = BONUS_SECONDS * TICKS;
        giZKills = 0;
        gbBonusOver = 0;
        giZInvul = 0;
        giZLastHp = -1;
        memset(gaZFly, 0, sizeof(gaZFly));
    }
    if (giZBanner > 0)
        giZBanner--;
    if (!bBonusFight())
        return;
    z = iZminiSlot();
    /* the flying dead */
    for (k = 0; k < 32; k++) {
        kgtEngineObject *o = gaZFly[k].p;
        if (!o)
            continue;
        if (o->iJumpIdx != READ_SCRIPT || o->iPlayerIdx != z || ++gaZFly[k].t > 200) {
            gaZFly[k].p = NULL;
            continue;
        }
        if (gkgtGameState.bPaused || iArcadeTickFrozen())
            continue;
        o->iXMomentum = o->iYMomentum = o->iXGravity = o->iYGravity = 0;
        if (gaZFly[k].vy || o->iPosY < o->iGroundY) {
            o->iPosX += gaZFly[k].vx;
            o->iPosY += gaZFly[k].vy;
            gaZFly[k].vy += 40000;
            if (getenv("TD_TEST") && gaZFly[k].vy >= 0 && gaZFly[k].vy < 40000)
                vPlatLog("TEST zombie peak %d px up", (o->iGroundY - o->iPosY) >> 16);
            if (o->iPosY >= o->iGroundY && gaZFly[k].vy > 0) {
                o->iPosY = o->iGroundY;
                gaZFly[k].vy = 0;
                gaZFly[k].vx /= 3;
            }
        } else {
            o->iPosX += gaZFly[k].vx;
            gaZFly[k].vx = gaZFly[k].vx * 9 / 10;
        }
        if (o->iPosX < 20 << 16) o->iPosX = 20 << 16;
        if (o->iPosX > 1260 << 16) o->iPosX = 1260 << 16;
    }
    if (gkgtGameState.bPaused || iArcadeTickFrozen() || gkgtGameState.dwRoundPhase != 1 || gbBonusOver)
        return;
    /* a hit player gets a moment to fight back (the horde doesn't pin him down) */
    {
        kgt_character_struct *pc = &gkgtLoadedCharacter[z ^ 1];
        if (giZInvul > 0) giZInvul--;
        if (giZLastHp >= 0 && pc->iHealth < giZLastHp)
            giZInvul = 90;
        giZLastHp = pc->iHealth;
    }
    if (gkgtLoadedCharacter[z ^ 1].iHealth <= 0) {
        gbBonusOver = 1;
        giZPts = giZKills * PTS_ZOMBIE;
        giZBanner = 4 * TICKS;
        return;
    }
    /* the horde's "life" stays full: the time decides */
    gkgtLoadedCharacter[z].iHealth = gkgtLoadedCharacter[z].iLifeMax;
    if (--giBonusTime <= 0) {
        gbBonusOver = 1;
        giZPts = giZKills * PTS_ZOMBIE;
        giZBanner = 4 * TICKS;
        gbFinishBypass = 1;
        vAddToHealth(&gkgtLoadedCharacter[z], -gkgtLoadedCharacter[z].iLifeMax);
        gbFinishBypass = 0;
    }
}

static void vBonusDraw(void)
{
    char sz[64];
    if (giZBanner > 0) {
        vTitle("BONUS STAGE", -1, 96, 5, 31, 24, 0);
        sprintf(sz, "ZOMBIES KILLED  %d", giZKills);
        vText(sz, -1, 150, 3, 31, 31, 31);
        sprintf(sz, "BONUS  %d", giZPts);
        vText(sz, -1, 182, 4, 31, 24, 0);
        return;
    }
    if (!bBonusFight() || gbBonusOver || !gpMkBattle)
        return;
    sprintf(sz, "%d", (giBonusTime + TICKS - 1) / TICKS);
    vText(sz, -1, 66, 5, 31, 31, 31);
    sprintf(sz, "ZOMBIES %d", giZKills);
    vText(sz, -1, 112, 2, 31, 24, 0);
}

/* ================================================================================================
   QA driver (test builds only: TD_TEST and TD_QA set).  Plays the game by itself so whole ladders,
   versus matches, challengers and continues can run unattended; logs a heartbeat and anything odd.
     TD_QA=ladder   1P plays arcade ladders (bot, kept alive, opponents worn down)
     TD_QA=vs       1P starts, 2P joins at once: versus matches; the loser alternates rematch /
                    no continue (the winner then goes on in the ladder); stages cycle
     TD_QA=chall    1P ladder; 2P barges in every third fight (HERE COMES A NEW CHALLENGER)
     TD_QA=attract  hands off: attract mode with demo fights
   TD_QA_SIDE=1 starts on the 2P side; TD_QA_FAT=1 does the fatality at FINISH HIM;
   TD_QA_GAMES=n quits after n games (QA DONE); TD_QA_CHARS=a,b,c fighter cells "col:row" to cycle.
   ================================================================================================ */
static int giQaOn = -1, giQaStartReq[2], giQaBtn[2], giQaGames, giQaFights, giQaMatches;
static int giQaLastStart = -100000, giQaTicks, giQaStillTicks, giQaSig, giQaFightTicks, giQaCharIdx, giQaStageIdx;
static kgtEngineObject *gpQaSel, *gpQaBattle, *gpQaCont;
static const char *gszQa = "";

int iArcadeQaFast(void)
{
    static int iFast = -1;
    if (iFast < 0) {
        iFast = (getenv("TD_TEST") && getenv("TD_FAST")) ? atoi(getenv("TD_FAST")) : 1;
        if (iFast < 1) iFast = 1;
        if (iFast > 50) iFast = 50;
    }
    return iFast;
}

static int bQaOn(void)
{
    if (giQaOn < 0) {
        giQaOn = getenv("TD_TEST") && getenv("TD_QA");
        if (giQaOn) gszQa = getenv("TD_QA");
    }
    return giQaOn;
}

/* the QA's own start presses and buttons, read where the real ones are */
static int bQaStart(int c)
{
    if (!bQaOn() || !giQaStartReq[c]) return 0;
    giQaStartReq[c] = 0;
    return 1;
}

static int iQaInput(int iSlot, int iInput)
{
    if (!bQaOn() || iSlot < 0 || iSlot > 1 || giQaBtn[iSlot] <= 0) return iInput;
    if ((giQaBtn[iSlot] & 0xff) > 0) {
        if ((giQaBtn[iSlot] & 0xff) > 2)
            iInput |= (giQaBtn[iSlot] >> 12) == 1 ? 0x10 : 0x20;   /* pressed, then released */
        giQaBtn[iSlot]--;
        if ((giQaBtn[iSlot] & 0xff) == 0) giQaBtn[iSlot] = 0;
    }
    return iInput;
}

static void vQaCells(void)
{
    /* the fighter cells to use: TD_QA_CHARS, or every real fighter in turn */
    char sz[64];
    int col, row, n = gkgtKgtSystem.shColumnsInSelectScreen, k, tries;
    const char *s = getenv("TD_QA_CHARS");
    if (s && *s) {
        int i = 0, idx = giQaCharIdx++;
        const char *p = s;
        /* pick entry idx % count */
        {
            int cnt = 1; const char *q;
            for (q = s; *q; q++) if (*q == ',') cnt++;
            idx %= cnt;
            for (q = s, i = 0; i < idx; q++) if (*q == ',') i++;
            p = q;
        }
        if (sscanf(p, "%d:%d", &col, &row) == 2) {
            sprintf(sz, "TD_P1CELL=%d,%d", col, row); _putenv(sz);
        }
        (void)p;
    } else {
        for (tries = 0; tries < 60; tries++) {
            k = giQaCharIdx++ % 50;
            if (n <= 0) break;
            if (bNameOk(gkgtKgtSystem.szCharacterNames[k]) && (gkgtKgtSystem.cCharacterModeFlags[k] & 3) == 3
                && bFileThere(gkgtKgtSystem.szCharacterNames[k], ".player")) {
                sprintf(sz, "TD_P1CELL=%d,%d", k % n, k / n); _putenv(sz);
                break;
            }
        }
    }
    /* 2P: a different fighter, chosen at random */
    for (tries = 0; tries < 200 && n > 0; tries++) {
        k = rand() % 50;
        if (bNameOk(gkgtKgtSystem.szCharacterNames[k]) && (gkgtKgtSystem.cCharacterModeFlags[k] & 3) == 3
            && bFileThere(gkgtKgtSystem.szCharacterNames[k], ".player")) {
            sprintf(sz, "TD_P2CELL=%d,%d", k % n, k / n); _putenv(sz);
            break;
        }
    }
}

static void vQaTick(int abStart[2])
{
    kgtEngineObject *pMenu = pFindObject(MENU_TRAVERSAL), *pSelect = pFindObject(CHARACTER_SELECT_SCREEN);
    kgtEngineObject *pBattle = pFindObject(BATTLE_STATE), *pCont = pFindObject(GAME_OVER_SCREEN);
    int side = getenv("TD_QA_SIDE") ? atoi(getenv("TD_QA_SIDE")) & 1 : 0, s, i, sig;
    int bVs = !strcmp(gszQa, "vs"), bChall = !strcmp(gszQa, "chall"), bAttract = !strcmp(gszQa, "attract");
    int iMax = getenv("TD_QA_GAMES") ? atoi(getenv("TD_QA_GAMES")) : 0;
    giQaTicks++;
    /* heartbeat (with memory: private bytes and the largest free address block) */
    if (giQaTicks % 5000 == 0) {
        PROCESS_MEMORY_COUNTERS_EX pm;
        MEMORY_BASIC_INFORMATION mbi;
        BYTE *p = NULL;
        SIZE_T big = 0, freeTot = 0;
        memset(&pm, 0, sizeof(pm));
        GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&pm, sizeof(pm));
        while (VirtualQuery(p, &mbi, sizeof(mbi)) == sizeof(mbi)) {
            if (mbi.State == MEM_FREE) { freeTot += mbi.RegionSize; if (mbi.RegionSize > big) big = mbi.RegionSize; }
            p = (BYTE *)mbi.BaseAddress + mbi.RegionSize;
            if ((UINT_PTR)p < (UINT_PTR)mbi.BaseAddress) break;
        }
        vPlatLog("QA mem private %u MB, free %u MB, largest free block %u MB", (unsigned)(pm.PrivateUsage >> 20), (unsigned)(freeTot >> 20), (unsigned)(big >> 20));
    }
    if (giQaTicks % 1000 == 0) {
        int st = giCurrentStoryStep[giStoryModeSide & 1];
        vPlatLog("QA hb t%d phase %d gs %d mode %d step %d p0 '%s' %d/%d p1 '%s' %d/%d games %d fights %d vs %d",
                 giQaTicks, giPhase, gkgtGameState.iGameStateNumber, gkgtGameState.kgtGameMode, st,
                 gkgtLoadedCharacter[0].kgtCore.szName, gkgtLoadedCharacter[0].iHealth, gkgtLoadedCharacter[0].iLifeMax,
                 gkgtLoadedCharacter[1].kgtCore.szName, gkgtLoadedCharacter[1].iHealth, gkgtLoadedCharacter[1].iLifeMax,
                 giQaGames, giQaFights, giQaMatches);
    }
    /* stall: nothing at all changes for 60 s of game time */
    sig = giPhase * 7919 + gkgtGameState.iGameStateNumber * 31 + gkgtGameState.iGameTimerInFrames
        + gkgtLoadedCharacter[0].iHealth * 3 + gkgtLoadedCharacter[1].iHealth * 5 + giCurrentStoryStep[0] * 101 + giCurrentStoryStep[1] * 103
        + (pBattle ? 1 : 0) + (pSelect ? 2 : 0) + (pMenu ? 4 : 0) + (pCont ? 8 : 0)
        + (gkgtLoadedCharacter[0].pkgtoSelf ? gkgtLoadedCharacter[0].pkgtoSelf->iSkillIdx * 13 + (gkgtLoadedCharacter[0].pkgtoSelf->iPosX >> 16) : 0)
        + (gkgtLoadedCharacter[1].pkgtoSelf ? gkgtLoadedCharacter[1].pkgtoSelf->iSkillIdx * 17 + (gkgtLoadedCharacter[1].pkgtoSelf->iPosX >> 16) : 0);
    if (sig == giQaSig && giPhase != PH_ATTRACT && giPhase != PH_ENTRY) {
        if (++giQaStillTicks == 60 * TICKS)
            vPlatLog("QA STALL phase %d gs %d mode %d (nothing changed for 60 s)", giPhase, gkgtGameState.iGameStateNumber, gkgtGameState.kgtGameMode);
    } else {
        giQaSig = sig;
        giQaStillTicks = 0;
    }
    if (bAttract)
        return;
    /* title: start a game */
    if (pMenu && pMenu->iProcessStep >= 2 && giPhase == PH_ATTRACT && !giQaStartReq[0] && !giQaStartReq[1]) {
        if (giQaTicks - giQaLastStart < 10 * TICKS)
            return;                     /* (the start is still being taken) */
        if (iMax && giQaGames >= iMax) {
            static int bDone;
            if (!bDone) { bDone = 1; vPlatLog("QA DONE games %d fights %d vs %d", giQaGames, giQaFights, giQaMatches); }
            return;
        }
        if (giQaTicks % 150 == 0) {
            giQaStartReq[side] = 1;
            giQaLastStart = giQaTicks;
            giQaGames++;
            vPlatLog("QA game %d start side %d", giQaGames, side);
        }
        return;
    }
    /* select: choose at once; versus test: the other side joins */
    if (pSelect != gpQaSel) {
        gpQaSel = pSelect;
        if (pSelect) {
            vQaCells();
            if (bVs && gkgtGameState.kgtGameMode == GAME_MODE_STORY)
                giQaStartReq[(giStoryModePlayerIdx & 1) ^ 1] = 1;
        }
    }
    if (pSelect && giPhase == PH_SELECT && giQaTicks % 40 == 0)
        gbSelAuto = 1;
    if (gbStageSel && giKodeTicks <= 0) {
        if (giQaStageIdx == 0 && getenv("TD_QA_STAGE0")) giQaStageIdx = atoi(getenv("TD_QA_STAGE0"));
        giStageCur = 1 + (giQaStageIdx++ % (giStageCount ? giStageCount : 1));
        vPlatLog("QA stage %s", gkgtKgtSystem.szStageNames[giStageList[giStageCur - 1]]);
        vStageChoose();
    }
    /* fights */
    if (pBattle != gpQaBattle) {
        gpQaBattle = pBattle;
        giQaFightTicks = 0;
        if (pBattle) {
            if (gkgtGameState.kgtGameMode == GAME_MODE_STORY) giQaFights++; else giQaMatches++;
        }
    }
    if (pBattle && !gbDemoFight) {
        giQaFightTicks++;
        if (giQaFightTicks == TICKS)
            vPlatLog("QA fight %s: '%s' vs '%s' stage '%s' sv12 %d", gkgtGameState.kgtGameMode == GAME_MODE_STORY ? "ladder" : "versus",
                     gkgtLoadedCharacter[0].kgtCore.szName, gkgtLoadedCharacter[1].kgtCore.szName, gkgtLoadedStage.kgtCore.szName, gshSysVars[12]);
        for (s = 0; s < 2; s++) {
            kgt_character_struct *c = &gkgtLoadedCharacter[s];
            int bPlayer = gkgtGameState.kgtGameMode == GAME_MODE_STORY ? s == 0 : 1;
            if (!bPlayer || !c->pkgtoSelf) continue;
            if (giFinishSlot >= 0) {
                c->bCpuControlled = 0;          /* (the winner's buttons pick the fatality) */
                continue;
            }
            c->bCpuControlled = 1;
            c->iCpuMode = 1;
            c->iCpuLevel = 100;
        }
        /* story: the player stays alive; the opponent is worn down so a fight lasts ~20 s */
        if (gkgtGameState.kgtGameMode == GAME_MODE_STORY && giFinishSlot < 0 && !giFatalityTicks) {
            kgt_character_struct *p = &gkgtLoadedCharacter[0];
            if (p->iLifeMax > 0 && p->iHealth > 0 && p->iHealth < p->iLifeMax / 2)
                p->iHealth = p->iLifeMax / 2;
            if (giQaFightTicks % 150 == 0)
                for (i = 1; i < 8; i++) {
                    kgt_character_struct *o = &gkgtLoadedCharacter[i];
                    if (o->pkgtoSelf && o->iHealth > o->iLifeMax / 12 + 1)
                        o->iHealth -= o->iLifeMax / 12;
                    else if (o->pkgtoSelf && o->iHealth > 1)
                        o->iHealth = 1;
                }
            /* challenger test: 2P barges in every third ladder fight, 8 s in */
            if (bChall && giQaFights % 3 == 2 && giQaFightTicks == 8 * TICKS && !gbChallenge) {
                giQaStartReq[(giStoryModePlayerIdx & 1) ^ 1] = 1;
                vPlatLog("QA challenger push %dP start: ladder %d credit %d flow %d phase %d", ((giStoryModePlayerIdx & 1) ^ 1) + 1,
                         bInLadder(), bHasCredit(), pFlowObject() != NULL, giPhase);
            }
        }
        /* versus: wear both down a little so matches end */
        if (gkgtGameState.kgtGameMode == GAME_MODE_VS_SINGLE && giFinishSlot < 0 && giQaFightTicks % 200 == 0)
            for (i = 0; i < 2; i++)
                if (gkgtLoadedCharacter[i].iHealth > gkgtLoadedCharacter[i].iLifeMax / 10)
                    gkgtLoadedCharacter[i].iHealth -= gkgtLoadedCharacter[i].iLifeMax / (12 + rand() % 6);
        /* FINISH HIM: do a fatality (alternating the two buttons) */
        if (giFinishSlot >= 0 && giFinishReady && !gbFinisherStarted && !giFinisherReq && getenv("TD_QA_FAT")) {
            int w = giFinishSlot ^ 1;
            int iWhich = getenv("TD_QA_FATBTN") ? atoi(getenv("TD_QA_FATBTN")) : 1 + (giQaFights & 1);
            if (!giQaBtn[w])
                giQaBtn[w] = iWhich == 2 ? 0x2004 : 0x1004;   /* 0x1004 kick (custom), 0x2004 other (own Finisher) */
        }
    }
    /* fatalities: what came out, and FINISH HIM that never ends */
    {
        static int iLastFat, iFinT;
        static int iShotAt, iShotN;
        if (giFatalityTicks && !iLastFat) {
            vPlatLog("QA FATALITY '%s' choice %d custom %d: slots '%s' / '%s'", gszFatName, giFinChoice, giCust,
                     gkgtLoadedCharacter[0].kgtCore.szName, gkgtLoadedCharacter[1].kgtCore.szName);
            iShotAt = getenv("TD_QA_SHOTS") ? giQaTicks + 2 * TICKS : 0;
        }
        if (iShotAt && giQaTicks == iShotAt) {
            char sz[96];
            sprintf(sz, "qa_%03d_%.10s_%.10s_c%d.bmp", iShotN++, gkgtLoadedCharacter[0].kgtCore.szName, gkgtLoadedCharacter[1].kgtCore.szName, giFinChoice);
            for (char *q = sz; *q; q++) if (*q == ' ' || *q == '\'') *q = '_';
            vSaveScreenshotAs(sz);
            iShotAt = 0;
            if (getenv("TD_QA_OBJS")) {
                int i;
                for (i = 0; i < 1024; i++) {
                    kgtEngineObject *o = &gkgtEngineObjects[i];
                    kgt_character_struct *c;
                    if (!o->iJumpIdx) continue;
                    c = o->iObjectType == SYSTEM_ENGINE_OBJECT ? (kgt_character_struct *)&gkgtKgtSystem :
                        o->iObjectType == STAGE_ENGINE_OBJECT ? (kgt_character_struct *)&gkgtLoadedStage :
                        o->iObjectType == DEMO_ENGINE_OBJECT ? (kgt_character_struct *)&gkgtLoadedDemo :
                        &gkgtLoadedCharacter[o->iPlayerIdx & 1];
                    vPlatLog("QA OBJ %d type %d pl %d skill %d '%s' x %d y %d draw %d", i, o->iObjectType, o->iPlayerIdx, o->iSkillIdx,
                             (c->kgtCore.pSkillsAlloc && o->iSkillIdx >= 0) ? c->kgtCore.pSkillsAlloc[o->iSkillIdx].szName : "?",
                             o->iPosX >> 16, o->iPosY >> 16, o->iDrawFlag);
                }
            }
        }
        iLastFat = giFatalityTicks;
        if (giFinishSlot >= 0) {
            if (++iFinT == 40 * TICKS)
                vPlatLog("QA FINISH STUCK: FINISH HIM on '%s' for 40 s (ready %d started %d intro %d)",
                         gkgtLoadedCharacter[giFinishSlot].kgtCore.szName, giFinishReady, gbFinisherStarted, giFatIntro);
        } else
            iFinT = 0;
    }
    /* continue screen */
    if (pCont != gpQaCont) {
        gpQaCont = pCont;
        if (pCont) {
            static int iAlt;
            vPlatLog("QA continue screen (challenger %d)", gbChallCont);
            if (gbChallCont && (iAlt++ & 1))
                giQaStartReq[giChallWinner ^ 1] = 1;     /* rematch */
            else if (!gbChallCont)
                giQaStartReq[giStoryModePlayerIdx & 1] = 1;
        }
    }
    (void)abStart;
}

/* ================================================================================================
   UMK3 ADDITIONS - ideas from Ultimate Mortal Kombat 3 (its PSX source), made with the game's own
   assets only (the announcer and fighter sounds in the .KGT / .player / .stage files, the arcade font):
   - announcer (the game already calls "<fighter> wins" itself): KO / KO2 in turn, DANGER once a round at low life, a crowd line now and then after an uppercut or a long combo
     ("unstoppable" / "who's your daddy"), the clock ticking through the last ten seconds;
   - "N HITS  X%" after a combo; versus winning streak; throw ratings (Kombat Kode);
   - Kombat Kodes on a versus screen after the stage select (three symbols per player);
   - CHOOSE YOUR DESTINY: novice / warrior / master - how much of the ladder is fought;
   - CPU ADAPTS: the difficulty goes up when the player wins rounds, down when he loses (diff_adjust);
   - the fighters picked, for the bookkeeping page.
   ================================================================================================ */
#define giCameraX BSS(int, giCameraX)
extern int giMechFreeTicks[8];
static int giCalloutT, gbCalloutUsed;                        /* a crowd line after a big moment */
static int gbDanger[2], giDangerT[2];                        /* DANGER, once a round each */
static int giTickSec = -1, giLastTimer;                      /* the clock's last seconds */
static int giCDmg[8], giCHits[8], giCAtt[8];                 /* the combo each slot is taking */
static int giComboShowT[2], giComboShowHits[2], giComboShowPct[2];  /* the popup, on the attacker's side */
static int giStreak[2], giStreakShowT, giStreakSide;         /* versus: matches won in a row */
static int giThrowMsgT;
static const char *gszThrowMsg = "";
static int giLastBattleStep = -1, giUmkRound = -1, gbPowerDone[2];
static int giShotT;                                          /* (test screenshots) */
static kgtEngineObject *gpUmkBattle;
/* Kombat Kodes */
static int giKodeTicks, giKodeMsgT, gaiKode[2][3], giKodeLast[2];
static const char *gszKodeMsg = "";
#define KODE_TICKS (4 * TICKS)

/* ---- the game's own sounds --------------------------------------------------------------------- */
static int iSysSound(const char *szName)
{
    kgt_core *k = &gkgtKgtSystem.kgtCore;
    int i;
    if (!k->pkgtSounds)
        return -1;
    for (i = 0; i < k->iSoundsCount; i++)
        if (!_stricmp(k->pkgtSounds[i].szName, szName))
            return i;
    return -1;
}

static void vPlaySysSound(const char *szName)
{
    int i = iSysSound(szName);
    if (i < 0)
        return;
    vSndSetNext(0, -1, 0);
    vHandlePlayingSingleSound(&gkgtKgtSystem.kgtCore.pkgtSounds[i]);
}

/* a stage sound whose name contains one of the |-separated words, -1 none */
static int iStageSound(const char *szWords)
{
    kgt_core *k = &gkgtLoadedStage.kgtCore;
    char szW[96], szLow[40], *w, *ctx;
    int i, j;
    if (!k->pkgtSounds)
        return -1;
    for (i = 0; i < k->iSoundsCount; i++) {
        for (j = 0; j < 32 && k->pkgtSounds[i].szName[j]; j++)
            szLow[j] = (char)tolower((unsigned char)k->pkgtSounds[i].szName[j]);
        szLow[j] = 0;
        snprintf(szW, sizeof(szW), "%s", szWords);
        for (w = strtok_s(szW, "|", &ctx); w; w = strtok_s(NULL, "|", &ctx))
            if (strstr(szLow, w))
                return i;
    }
    return -1;
}

static void vPlayStageSound(const char *szWords)
{
    int i = iStageSound(szWords);
    if (i < 0)
        return;
    vSndSetNext(0, -1, 0);
    vHandlePlayingSingleSound(&gkgtLoadedStage.kgtCore.pkgtSounds[i]);
}

/* the stage's own fatality (HEAVY PUNCH at FINISH HIM): 1 the Leviathan's hooks (its clock / wall
   sounds), 2 a lightning strike (the stages with thunder), 0 none */
static int iStageFatKind(void)
{
    if (!S.bEnabled || !S.bStageFat)
        return 0;
    if (iStageSound("clock gong|wall opening") >= 0)
        return 1;
    if (iStageSound("thunder") >= 0)
        return 2;
    return 0;
}

/* main.c: a sound about to play - the announcer's KO takes turns with the system's other KO */
kgtSound *pArcadeSoundSwap(kgtSound *pSound)
{
    kgt_core *k = &gkgtKgtSystem.kgtCore;
    int i;
    if (!S.bEnabled || !S.bMkVoice || !pSound || !k->pkgtSounds || pSound < k->pkgtSounds || pSound >= k->pkgtSounds + k->iSoundsCount)
        return pSound;
    if (!_stricmp(pSound->szName, "KO2.wav") && (rand() & 1) && (i = iSysSound("KO.wav")) >= 0)
        return &k->pkgtSounds[i];
    return pSound;
}

/* battle.c (a script's sound) / iPlayCharSound: where the sound comes from - a fighter's sound is
   placed in stereo by his position, and a new cry of his cuts his last one short */
void vArcadeSndContext(kgtEngineObject *pObj, kgtSound *pSound)
{
    static const char *const aszVoice[] = { "hurt", "aah", "ugh", "argh", "scream", "pain", "humpf", "groan",
        "grunt", "ouch", "ooh", "uff", "yell", "cri" };
    kgt_character_struct *c;
    char szLow[40];
    int s, k, iPan = 0, bVoice = 0;
    if (!S.bEnabled || !pObj || !pSound)
        return;
    s = pObj->iPlayerIdx;
    if (s < 0 || s > 7 || (pObj->iObjectType != PLAYER_ENGINE_OBJECT && pObj->iObjectType != STORY_ENGINE_OBJECT
                           && pObj->iObjectType != CHARACTER_ENGINE_OBJECT))
        return;
    c = &gkgtLoadedCharacter[s];
    if (!c->kgtCore.pkgtSounds || pSound < c->kgtCore.pkgtSounds || pSound >= c->kgtCore.pkgtSounds + c->kgtCore.iSoundsCount)
        return;                         /* (not the fighter's own sound) */
    if (S.bSndPan)
        iPan = ((pObj->iPosX >> 16) - giCameraX - 320) * 100 / 320;
    for (k = 0; k < 32 && pSound->szName[k]; k++)
        szLow[k] = (char)tolower((unsigned char)pSound->szName[k]);
    szLow[k] = 0;
    for (k = 0; k < (int)(sizeof(aszVoice) / sizeof(aszVoice[0])); k++)
        if (strstr(szLow, aszVoice[k]))
            bVoice = 1;
    vSndSetNext(iPan, s, bVoice);
}

/* brain.c: CPU LEARNS on? */
int iArcadeBrainLearns(void)
{
    return S.bEnabled && S.bCpuLearn;
}

/* ---- Kombat Kodes ------------------------------------------------------------------------------ */
static void vKodesOff(void)
{
    giMechNoThrows = giMechNoBlock = 0;
    gbKodeThrowsOn = gbKodeDark = gbKodeSilent = gbKodeRun = 0;
    giKodePower[0] = giKodePower[1] = 0;
}

/* the six symbols entered (1P's three, then 2P's) switch a kode on */
static void vKodeApply(void)
{
    static const struct { const char *szKode, *szName; int iWhat; } a[] = {
        { "100100", "THROWING DISABLED", 1 }, { "020020", "BLOCKING DISABLED", 2 },
        { "033000", "PLAYER 1 HALF POWER", 3 }, { "000033", "PLAYER 2 HALF POWER", 4 },
        { "707000", "PLAYER 1 QUARTER POWER", 5 }, { "000707", "PLAYER 2 QUARTER POWER", 6 },
        { "688422", "DARK KOMBAT", 7 }, { "466466", "UNLIMITED RUN", 8 },
        { "300300", "SILENT KOMBAT", 9 }, { "010010", "THROWING ENCOURAGED", 10 } };
    char sz[8];
    int k;
    sprintf(sz, "%d%d%d%d%d%d", gaiKode[0][0], gaiKode[0][1], gaiKode[0][2], gaiKode[1][0], gaiKode[1][1], gaiKode[1][2]);
    for (k = 0; k < (int)(sizeof(a) / sizeof(a[0])); k++)
        if (!strcmp(sz, a[k].szKode))
            break;
    if (k == (int)(sizeof(a) / sizeof(a[0])))
        return;
    switch (a[k].iWhat) {
    case 1: giMechNoThrows = 1; break;
    case 2: giMechNoBlock = 1; break;
    case 3: giKodePower[0] = 50; break;
    case 4: giKodePower[1] = 50; break;
    case 5: giKodePower[0] = 25; break;
    case 6: giKodePower[1] = 25; break;
    case 7: gbKodeDark = 1; break;
    case 8: gbKodeRun = 1; break;
    case 9: gbKodeSilent = 1; break;
    case 10: gbKodeThrowsOn = 1; break;
    }
    gszKodeMsg = a[k].szName;
    giKodeMsgT = 150;
    vPlaySysSound("Trophy.wav");
    vPlatLog("kombat kode %s: %s", sz, a[k].szName);
}

/* after the versus stage select: the kode screen (vStageChoose starts it) */
static void vKodeStart(void)
{
    memset(gaiKode, 0, sizeof(gaiKode));
    giKodeTicks = KODE_TICKS;
    giKodeMsgT = 0;
    giKodeLast[0] = giRaw[0];
    giKodeLast[1] = giRaw[1];
}

/* one tick of the kode screen; returns 1 while it is up */
static int bKodeTick(void)
{
    int c;
    if (giKodeTicks <= 0)
        return 0;
    if (giKodeMsgT > 0) {               /* the kode's name on the screen, then the fight */
        if (--giKodeMsgT == 0)
            giKodeTicks = 0;
        return giKodeTicks > 0;
    }
    for (c = 0; c < 2; c++) {
        int iNew = giRaw[c] & ~giKodeLast[c];
        giKodeLast[c] = giRaw[c];
        /* LIGHT PUNCH, HEAVY PUNCH, KICK turn the three symbols (UMK3: LP, BLOCK, LK) */
        if (iNew & 0x80) gaiKode[c][0] = (gaiKode[c][0] + 1) % 10;
        if (iNew & 0x20) gaiKode[c][1] = (gaiKode[c][1] + 1) % 10;
        if (iNew & 0x10) gaiKode[c][2] = (gaiKode[c][2] + 1) % 10;
        if (iNew)
            vPlaySysSound("hitlow.wav");
    }
    if (getenv("TD_TEST") && getenv("TD_KODE") && strlen(getenv("TD_KODE")) == 6) {   /* (test: that kode entered) */
        const char *k = getenv("TD_KODE");
        for (c = 0; c < 6; c++)
            gaiKode[c / 3][c % 3] = k[c] - '0';
    }
    if (getenv("TD_TEST") && getenv("TD_UMKSHOT") && giKodeTicks == KODE_TICKS - 40)
        vSaveScreenshotAs("umk_kode.bmp");
    if (--giKodeTicks == 0) {
        vKodeApply();
        if (giKodeMsgT > 0)
            giKodeTicks = 1;            /* (kept up while the name shows) */
    }
    return giKodeTicks > 0;
}

static void vDrawKode(void)
{
    char sz[32];
    int c, k;
    vFill(0, 0, 640, 480, wColor(0, 0, 0), 0);
    vTitle("VERSUS", -1, 40, 5, 31, 4, 4);
    if (giKodeMsgT > 0) {
        vTitle("KOMBAT KODE", -1, 170, 3, 31, 24, 0);
        vText(gszKodeMsg, -1, 230, iTextWidth(gszKodeMsg, 3) > 620 ? 2 : 3, 31, 31, 31);
        return;
    }
    vText("ENTER A KOMBAT KODE", -1, 120, 2, 31, 24, 0);
    for (c = 0; c < 2; c++) {
        int x0 = c == 0 ? 60 : 380;
        vText(c == 0 ? "1P" : "2P", x0 + 84, 170, 3, 31, 31, 31);
        for (k = 0; k < 3; k++) {
            int x = x0 + k * 72;
            vFill(x, 214, 60, 64, wColor(10, 0, 0), 0);
            vFill(x + 3, 217, 54, 58, wColor(2, 2, 2), 0);
            sprintf(sz, "%d", gaiKode[c][k]);
            vText(sz, x + 14, 226, 4, 31, 24, 0);
        }
    }
    vText("LIGHT PUNCH / HEAVY PUNCH / KICK: CHANGE A SYMBOL", -1, 320, 1, 24, 24, 24);
    sprintf(sz, "%d", (giKodeTicks + TICKS - 1) / TICKS);
    vTextNum(sz, -1, 380, 4, 31, 31, 31);
}

/* ---- CHOOSE YOUR DESTINY ----------------------------------------------------------------------- */
/* plain fights (shuffled opponents) in the ladder stretch around story step iStep */
static int iStretchFights(int iStep, int *piDone)
{
    kgtStoryEntry *a = gkgtLoadedCharacter[0].kgtStoryEntries;
    int i, iFrom = 0, n = 0, d = 0;
    if (iStep > 99) iStep = 99;
    for (i = iStep; i >= 0; i--) {
        int t = a[i].cStoryType & 0xf;
        if (i < iStep && (t == 3 || t == 4 || t == 0)) { iFrom = i + 1; break; }
    }
    for (i = iFrom; i < 100; i++) {
        int t = a[i].cStoryType & 0xf;
        if (i > iFrom && (t == 3 || t == 4 || t == 0))
            break;
        if (bShuffleable(&a[i])) {
            n++;
            if (i <= iStep) d++;
        }
    }
    if (piDone) *piDone = d;
    return n;
}

/* fights in each tower (0 novice, 1 warrior, 2 master = all) for a ladder of n plain fights */
static int iTowerFights(int iTower, int n)
{
    int k = iTower == 0 ? 6 : (iTower == 1 ? 10 : n);
    if (iTower == 0 && n <= 10) k = n / 2;
    if (iTower == 1 && n <= 10) k = n * 3 / 4;
    return k < 1 ? 1 : (k > n ? n : k);
}

/* engine.c (vArcadeLadderOrder, before each story step): the chosen tower's last plain fight is won -
   the rest of the plain fights are skipped (the bonus fight and the end stay) */
static void vTowerSkip(void)
{
    kgtStoryEntry *a = gkgtLoadedCharacter[0].kgtStoryEntries;
    int iCur = giCurrentStoryStep[giStoryModeSide & 1], n, d, j, k;
    if (!S.bTowers || giTowerRun != giLadderRun || giTower >= 2 || iCur < 0 || iCur >= 99)
        return;
    n = iStretchFights(iCur, &d);
    if (d < iTowerFights(giTower, n))
        return;
    /* the next fight (past the story scenes between the fights) is a plain one: on to the first entry
       after the plain fights */
    for (k = iCur + 1; k < 100 && (a[k].cStoryType & 0xf) == 2; k++)
        ;
    if (k >= 100 || !bShuffleable(&a[k]))
        return;
    for (j = k; j < 100 && ((a[j].cStoryType & 0xf) == 2 || bShuffleable(&a[j])); j++)
        ;
    if (j < 100) {
        vPlatLog("tower %d: %d of %d fights won, step %d -> %d", giTower, d, n, iCur, j);
        giCurrentStoryStep[giStoryModeSide & 1] = j - 1;   /* (the ++ lands there) */
    }
}

static void vDrawTower(void)
{
    static const char *const aszT[3] = { "NOVICE", "WARRIOR", "MASTER" };
    char sz[32];
    int k, n = iStretchFights(giCurrentStoryStep[giStoryModeSide & 1] < 0 ? 0 : giCurrentStoryStep[giStoryModeSide & 1], NULL);
    vFill(0, 0, 640, 480, wColor(0, 0, 0), 0);
    vTitle("CHOOSE YOUR", -1, 60, 4, 31, 4, 4);
    vTitle("NIGHTMARE", -1, 104, 5, 31, 4, 4);
    for (k = 0; k < 3; k++) {
        int x = 40 + k * 196, sel = k == giTowerSel;
        vFill(x, 190, 168, 170, sel ? wColor(31, 20, 0) : wColor(8, 0, 0), 0);
        vFill(x + 4, 194, 160, 162, wColor(2, 1, 1), 0);
        vText(aszT[k], x + 84 - iTextWidth(aszT[k], 2) / 2, 220, 2, sel ? 31 : 22, sel ? 24 : 22, sel ? 0 : 22);
        /* the tower: one block a fight */
        {
            int f = iTowerFights(k, n), b, h = 84 / (f > 0 ? f : 1) - 2;
            if (h > 8) h = 8;
            if (h < 2) h = 2;
            for (b = 0; b < f && b < 28; b++)
                vFill(x + 64, 348 - (b + 1) * (h + 2), 40, h, sel ? wColor(31, 6, 4) : wColor(14, 3, 2), 0);
        }
        sprintf(sz, "%d FIGHTS", iTowerFights(k, n));
        vText(sz, x + 84 - iTextWidth(sz, 1) / 2, 248, 1, 24, 24, 24);
    }
    sprintf(sz, "%d", (giTowerTicks + TICKS - 1) / TICKS);
    vTextNum(sz, -1, 380, 3, 31, 31, 31);
    vText("LEFT / RIGHT: TOWER    BUTTON: OK", -1, 440, 2, 24, 24, 24);
}

/* one tick of the tower choice (the game waits); returns 1 while it is up */
static int bTowerTick(void)
{
    static int iLast;
    int iNew, c = 0;
    if (giTowerTicks <= 0)
        return 0;
    iNew = giRaw[c] & ~iLast;
    iLast = giRaw[c];
    if (iNew & IN_BACK) { giTowerSel = (giTowerSel + 2) % 3; vPlaySysSound("hitlow.wav"); }
    if (iNew & IN_FORWARD) { giTowerSel = (giTowerSel + 1) % 3; vPlaySysSound("hitlow.wav"); }
    if (getenv("TD_TEST") && getenv("TD_UMKSHOT") && giTowerTicks == 10 * TICKS - 40)
        vSaveScreenshotAs("umk_tower.bmp");
    if (getenv("TD_TEST") && getenv("TD_TOWER"))
        giTowerSel = atoi(getenv("TD_TOWER")) % 3;      /* (test: that tower) */
    if (bQaOn() && giTowerTicks < 10 * TICKS - 60)
        iNew |= 0x80;                   /* (QA: takes the highlighted one) */
    if ((iNew & IN_BUTTONS) || --giTowerTicks <= 0) {
        giTower = giTowerSel;
        giTowerTicks = 0;
        giAdapt = giTower - 1;          /* (UMK3: the towers start easier / harder) */
        vPlatLog("tower chosen: %d", giTower);
    }
    return giTowerTicks > 0;
}

/* ---- a round is over (the battle's flow: 411 / 421 story, 521 / 531 versus, the rest draws) ----- */
static void vUmkRoundOver(int w)
{
    if (getenv("TD_TEST"))
        vPlatLog("TEST round over: winner %d (step %d, f%u)", w, giLastBattleStep, gdwFrame);
    /* CPU ADAPTS (the arcade ladder, the player on slot 0) */
    if (gkgtGameState.kgtGameMode == GAME_MODE_STORY && !gbDemoFight && !gkgtLoadedCharacter[0].bCpuControlled && iZminiSlot() < 0) {
        if (w == 0) {
            giLossRow = 0;
            if (++giAdapt > 2) giAdapt = 2;
        } else if (w == 1) {
            if (++giLossRow >= 2) giAdapt = -2;
            else if (--giAdapt < -2) giAdapt = -2;
        }
    }
    /* versus: the winner's streak */
    if (gkgtGameState.kgtGameMode == GAME_MODE_VS_SINGLE && !gbDemoFight && w >= 0
        && gkgtLoadedCharacter[w].iWins >= gkgtGameState.iRoundsAmount) {
        giStreak[w]++;
        giStreak[w ^ 1] = 0;
        if (S.bMkMsgs && giStreak[w] >= 2) {
            giStreakSide = w;
            giStreakShowT = 3 * TICKS;
        }
    }
}

/* battle.c: a throw landed - the ratings of THROWING ENCOURAGED (UMK3 picks one at random) */
void vArcadeThrowLanded(int iThrower)
{
    static const char *const a[5] = { "OUTSTANDING THROW!", "SUPERB THROW!", "EXCELLENT THROW!", "WELL DONE THROW!", "YES!" };
    (void)iThrower;
    if (!S.bEnabled || !S.bMkMsgs || !gbKodeThrowsOn || giThrowMsgT > 60)
        return;
    gszThrowMsg = a[rand() % 5];
    giThrowMsgT = 120;
}

/* vArcadeHitFx: a clean hit - the combo's damage, the crowd's line */
static void vUmkHit(kgtEngineObject *pObj, kgtEngineObject *pOther, int iDamage, int bUpper)
{
    int v = pOther->iPlayerIdx & 7, n;
    if (pOther->iObjectType != PLAYER_ENGINE_OBJECT)
        return;
    n = gkgtLoadedCharacter[v].iComboCount;     /* (hits before this one) */
    if (n == 0)
        giCDmg[v] = 0;
    giCDmg[v] += iDamage;
    giCHits[v] = n + 1;
    giCAtt[v] = pObj ? pObj->iPlayerIdx & 7 : v ^ 1;
    if (S.bMkVoice && !gbDemoFight && !gbCalloutUsed && !giCalloutT && (bUpper || n + 1 >= 4) && rand() % 100 < 30) {
        giCalloutT = 30;
        gbCalloutUsed = 1;              /* (once a round at most) */
    }
}

/* every tick (vMkTick) */
static void vUmkTick(kgtEngineObject *pBattle)
{
    int s;
    if (giPhase == PH_ATTRACT)
        giStreak[0] = giStreak[1] = 0;
    /* the fighters picked: counted as the fight after a select screen starts */
    if (pBattle && pBattle != gpUmkBattle && gbPickPending && !gbDemoFight) {
        int iMode = gkgtGameState.kgtGameMode, k;
        gbPickPending = 0;
        for (k = 0; k < (iMode == GAME_MODE_VS_SINGLE ? 2 : 1); k++) {
            int i = gkgtGameState.iCharSelect[k];
            if (i >= 0 && i < 50)
                giBkPicks[i]++;
        }
    }
    /* CHOOSE YOUR DESTINY: before the first fight of a new ladder */
    if (pBattle && pBattle != gpUmkBattle && S.bTowers && gkgtGameState.kgtGameMode == GAME_MODE_STORY && !gbDemoFight
        && !gbChallenge && giTowerRun != giLadderRun) {
        giTowerRun = giLadderRun;
        giTowerSel = giTower;
        giTowerTicks = 10 * TICKS;
    }
    if (pBattle != gpUmkBattle) {
        gpUmkBattle = pBattle;
        giLastBattleStep = -1;
        giUmkRound = -1;
        if (gkgtGameState.kgtGameMode != GAME_MODE_VS_SINGLE || gbDemoFight)
            vKodesOff();
    }
    if (bTowerTick())
        return;
    if (gbMenu || gkgtGameState.bPaused || iArcadeTickFrozen())
        return;
    /* timed things */
    if (giShotT > 0 && --giShotT == 0)
        vSaveScreenshotAs("umk_combo.bmp");     /* (test) */
    if (giComboShowT[0] > 0) giComboShowT[0]--;
    if (giComboShowT[1] > 0) giComboShowT[1]--;
    if (giDangerT[0] > 0) giDangerT[0]--;
    if (giDangerT[1] > 0) giDangerT[1]--;
    if (giStreakShowT > 0) giStreakShowT--;
    if (giThrowMsgT > 0) giThrowMsgT--;
    if (!pBattle)
        return;
    /* a new round: once-a-round things again; Kombat Kode power */
    if (gkgtGameState.iCurrentRound != giUmkRound) {
        giUmkRound = gkgtGameState.iCurrentRound;
        gbDanger[0] = gbDanger[1] = 0;
        gbCalloutUsed = 0;
        giCalloutT = 0;
        gbPowerDone[0] = gbPowerDone[1] = 0;
        giTickSec = -1;
    }
    for (s = 0; s < 2; s++) {
        kgt_character_struct *c = &gkgtLoadedCharacter[s];
        if (!gbPowerDone[s] && giKodePower[s] && c->iLifeMax > 1 && c->iHealth == c->iLifeMax) {
            gbPowerDone[s] = 1;
            c->iHealth = c->iLifeMax * giKodePower[s] / 100;
        }
        if (gbKodeRun)
            giRunMeter[s] = MK_RUN_MAX;
    }
    /* the round flow: who won */
    if (pBattle->iProcessStep != giLastBattleStep) {
        int st = pBattle->iProcessStep, w = -2;
        switch (st) {
        case 411: case 521: w = 0; break;
        case 421: case 531: w = 1; break;
        case 431: case 511: case 541: w = -1; break;
        }
        giLastBattleStep = st;
        if (w != -2)
            vUmkRoundOver(w);
    }
    /* combos over: the popup */
    for (s = 0; s < 2; s++) {
        kgt_character_struct *c = &gkgtLoadedCharacter[s];
        if (giCHits[s] && (c->iComboCount == 0 || giMechFreeTicks[s] > 0)) {
            if (giCHits[s] >= 2 && S.bComboPct && c->iLifeMax > 0) {
                int a = giCAtt[s] & 1;
                giComboShowT[a] = 150;
                giComboShowHits[a] = giCHits[s];
                giComboShowPct[a] = (giCDmg[s] * 100 + c->iLifeMax / 2) / c->iLifeMax;
                if (getenv("TD_TEST") && getenv("TD_UMKSHOT") && giComboShowHits[a] >= 3) {
                    static int bShot;
                    if (!bShot++) giShotT = 12;
                }
            }
            giCHits[s] = 0;
        }
    }
    if (giFinishSlot >= 0 || gkgtLoadedCharacter[0].iHealth <= 0 || gkgtLoadedCharacter[1].iHealth <= 0) {
        giCalloutT = 0;
        return;                         /* (the fight is decided: no more lines) */
    }
    /* the crowd's line */
    if (giCalloutT > 0 && --giCalloutT == 0)
        vPlaySysSound(rand() & 1 ? "unstoppable.wav" : "whos your daddy.wav");
    if (!S.bMkVoice || gbDemoFight)
        return;
    /* DANGER: once a round at 5% life or less */
    for (s = 0; s < 2; s++) {
        kgt_character_struct *c = &gkgtLoadedCharacter[s];
        if (!gbDanger[s] && c->iLifeMax > 1 && c->iHealth > 0 && c->iHealth * 100 <= c->iLifeMax * 5) {
            gbDanger[s] = 1;
            giDangerT[s] = 150;
            if (!iPlayCharSound(s, "hurt|pain|scream|aah|ugh|argh", 1))
                vPlaySysSound("FX9.wav");
        }
    }
    /* the clock: a tick each of the last ten seconds */
    {
        int t = gkgtGameState.iGameTimerInFrames;
        if (t > 0 && t <= 10 * TICKS && t < giLastTimer && t / TICKS != giTickSec) {
            giTickSec = t / TICKS;
            vPlaySysSound("hitlow.wav");
        }
        giLastTimer = t;
    }
}

/* drawn with the MK things (vMkDraw) */
static void vUmkDraw(void)
{
    char sz[48];
    int s;
    if (giTowerTicks > 0 || !gpMkBattle || (giPhase != PH_PLAYING && giPhase != PH_DEMO_FIGHT))
        return;
    /* DARK KOMBAT: the lights are out, now and then a flash */
    if (gbKodeDark && (gdwFrame % 280) > 7) {
        vFill(0, 0, 640, 480, wColor(0, 0, 0), 1);
        vFill(0, 0, 640, 480, wColor(0, 0, 0), 1);
        vFill(0, 0, 640, 480, wColor(0, 0, 0), 1);
    }
    if (getenv("TD_TEST") && getenv("TD_PCTSHOW")) {    /* (test: the damage line on both sides, all the time) */
        giComboShowT[0] = giComboShowT[1] = 2;
        giComboShowPct[0] = 37;
        giComboShowPct[1] = 100;
    }
    for (s = 0; s < 2; s++) {
        if (giComboShowT[s] > 0) {
            int y = 96, x;
            /* (the game shows the hit count itself, with its own "HITS" and digits) */
            sprintf(sz, "%d%% DAMAGE", giComboShowPct[s]);
            /* one font for the whole line: the title font, red like the game's HITS (pixel font without it) */
            x = s == 0 ? 24 : 616 - iTitleWidth(sz, 3);
            vTitle(sz, x, y + 26, 3, 31, 4, 4);
        }
        if (giDangerT[s] > 0 && ((gdwFrame / 8) & 1)) {
            int x = s == 0 ? 96 : 544 - iTitleWidth("DANGER!", 2);
            vTitle("DANGER!", x, 78, 2, 31, 4, 4);
        }
    }
    if (giStreakShowT > 0) {
        if (giStreak[giStreakSide] >= 5)
            sprintf(sz, "%dP INCREDIBLE WINNING STREAK", giStreakSide + 1);
        else
            sprintf(sz, "%dP  %d WINS IN A ROW", giStreakSide + 1, giStreak[giStreakSide]);
        vText(sz, -1, 210, iTextWidth(sz, 3) > 620 ? 2 : 3, 31, 24, 0);
    }
    if (giThrowMsgT > 0)
        vText(gszThrowMsg, -1, 128, 3, 31, 31, 31);
}
