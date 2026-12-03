/*
 * mech.c - TERRORDROME ARCADE: optional fixes to the fighting mechanics (not part of the original
 * program).  Every fix is off (original behaviour) unless its key in section [Mech] of game.ini
 * says otherwise; the keys are written with their defaults on first start.
 *
 * All times are engine ticks: the game runs 100 ticks per second (main.c, giFrameMs = 10), so one
 * 60 fps frame is about 1.7 ticks.
 *
 * Hooks (marked "MECH" in the engine):
 *   input.c  vGetPlayerInputs            gdwMechTick counts the ticks along with giInputBufferPos
 *   battle.c iHandlePlayerCommandSequence  input leniency, hit-stop buffering, no repeat firing
 *   battle.c process_COM_skillblock      button sync
 *   battle.c vProcessInputsIntoSkills    vMechCommitCommand when a command's skill starts
 *   battle.c vHandleHitboxEffects        juggle limit / hit cap, throw protection, air overheads,
 *                                        CPU mix-up reading, combo scaling, chip damage
 *   battle.c vHitboxHandling             vMechTick (per-tick combo bookkeeping)
 *   battle.c vjmpReadScript              frozen-tick ring, hitstun decay, round-start reset
 *   battle.c vHandleHitboxEffects        (UMK3) block break, juggle damage, corner push-out, throw
 *                                        escape, Kombat Kodes without throws / blocks
 */
#include "kgt.h"

#define gszCurrentDirectory BSS(char[256], gszCurrentDirectory)
#define gpkgtCurrentEngineObject BSS(kgtEngineObject *, gpkgtCurrentEngineObject)  /* 0x4cfa00 */
#define giInputBufferPos BSS(int, giInputBufferPos)  /* 0x447ee0: current frame in giInputBuffer (0-1023) */
#define giCameraX BSS(int, giCameraX)
int iHandlePlayerCommandSequence(int iCommandIdx);   /* battle.c */
#define OBJ_FLAGS(pObj) (*(int *)&(pObj)->pWork015E)   /* = kgtEngineObject.iStateFlags (battle.c) */

/* ---- settings ([Mech] in game.ini) --------------------------------------------------------- */
int giMechInputLeniency;        /* ticks the direction of a motion's last (button) input may come before the press; 0 off, 5 suggested */
int giMechButtonSync;           /* ticks within which the buttons of a multi-button input count as pressed together; 0 off, 3 suggested */
int giMechBufferHitstop;        /* 1: ticks spent frozen (hit stop, PS stop, pause) do not use up a command's time */
int giMechNoRepeatFire;         /* 1: one button press cannot start the same command twice (always on with BufferHitstop) */
int giMechComboScaleStart;      /* combo hit (0-based) from which the global scaling applies; 0 = off */
int giMechComboScaleStep;       /* percent less per hit already in the combo; 0 = off */
int giMechComboScaleFloor;      /* lowest percent */
int giMechJuggleLimit;          /* hits an airborne player in a hit reaction can take; 0 = off */
int giMechComboMaxHits;         /* hits after which a player in a hit reaction cannot be hit again; 0 = off */
int giMechHitstunDecayStart;    /* ticks of a combo before its hit reactions start to speed up */
int giMechHitstunDecayRate;     /* percent faster per second after that (capped at 2x); 0 = off */
int giMechAirOverhead;          /* attacks of a player at least this many pixels above the ground cannot be guarded crouching; 0 = off */
int giMechChipPercent = 100;    /* percent of the normal chip (shave) damage */
int giMechChipNoKO;             /* 1: chip damage cannot knock out */
int giMechThrowProtect;         /* ticks after a hit or guard reaction during which throw boxes cannot be hit; 0 = off */
int giMechCpuReadMixups = 100;  /* percent chance that a guarding CPU picks the right guard against highs/lows (100 = original) */
/* UMK3 rules (switched by the operator menu, arcade.c) */
int giMechBlockBreak;           /* 1: a guard the chip damage would KO through breaks - the attack hits clean */
int giMechJugglePct = 100;      /* percent damage of a hit on an opponent already juggled in the air */
int giMechCornerOut;            /* 1: pressure on a cornered opponent pushes the attacker back out */
int giMechThrowEscape;          /* 1: holding away escapes a throw; no throws with your back to the wall */
int giMechNoThrows, giMechNoBlock;  /* Kombat Kodes: throwing / blocking disabled */

/* ---- state --------------------------------------------------------------------------------- */
DWORD gdwMechTick;              /* ticks since start, advanced with giInputBufferPos */
BYTE gcMechFrozen[8][1024];     /* per player and input-buffer slot: the player was frozen that tick */
int giMechUsedCmd[8] = { -1, -1, -1, -1, -1, -1, -1, -1 };  /* command last started ... */
DWORD gdwMechUsedTick[8];       /* ... and the tick of its last input */
int giMechCandCmd[8];           /* command found by the last iHandlePlayerCommandSequence ... */
DWORD gdwMechCandTick[8];       /* ... and the tick of its last input */
int giMechCommitSkill[8];       /* skill last started by a command ... */
DWORD gdwMechCommitTick[8];     /* ... and when */
int giMechOnlyMultiButton;      /* iHandlePlayerCommandSequence: skip commands whose last input has fewer than 2 buttons */
int giMechAirHits[8];           /* hits taken in the air during the current hit reaction */
int giMechComboTicks[8];        /* ticks in hit reactions without a break */
int giMechFreeTicks[8];         /* ticks since the last hit or guard reaction */
int giMechPressure[8];          /* hits and guards taken in a row near a wall (corner push-out) */
int giMechPushX[8], giMechPushT[8];  /* corner push-out of an attacker: x speed (16.16), ticks left */

static int iMechIni(const char *szIni, const char *szKey, int iDefault)
{
    char szBuf[64];
    if (GetPrivateProfileStringA("Mech", szKey, "", szBuf, sizeof(szBuf), szIni) == 0) {
        sprintf(szBuf, "%d", iDefault);
        WritePrivateProfileStringA("Mech", szKey, szBuf, szIni);
        return iDefault;
    }
    return atoi(szBuf);
}

/* reads [Mech] once (from vMechTick and iHandlePlayerCommandSequence, whichever runs first) */
void vMechEnsureInit(void)
{
    static int bInit;
    char szIni[300];

    if (bInit)
        return;
    bInit = 1;
    sprintf(szIni, "%s\\game.ini", gszCurrentDirectory);
    giMechInputLeniency = iMechIni(szIni, "InputLeniency", 5);
    giMechButtonSync = iMechIni(szIni, "ButtonSync", 3);
    giMechBufferHitstop = iMechIni(szIni, "BufferHitstop", 1);
    giMechNoRepeatFire = iMechIni(szIni, "NoRepeatFire", 1);
    giMechComboScaleStart = iMechIni(szIni, "ComboScaleStart", 2);
    giMechComboScaleStep = iMechIni(szIni, "ComboScaleStep", 10);
    giMechComboScaleFloor = iMechIni(szIni, "ComboScaleFloor", 30);
    giMechJuggleLimit = iMechIni(szIni, "JuggleLimit", 8);
    giMechComboMaxHits = iMechIni(szIni, "ComboMaxHits", 30);
    giMechHitstunDecayStart = iMechIni(szIni, "HitstunDecayStart", 300);
    giMechHitstunDecayRate = iMechIni(szIni, "HitstunDecayRate", 50);
    giMechAirOverhead = iMechIni(szIni, "AirOverhead", 24);
    giMechChipPercent = iMechIni(szIni, "ChipPercent", 100);
    giMechChipNoKO = iMechIni(szIni, "ChipNoKO", 0);
    giMechThrowProtect = iMechIni(szIni, "ThrowProtect", 0);
    giMechCpuReadMixups = iMechIni(szIni, "CpuReadMixups", 100);
    if (giMechInputLeniency > 30) giMechInputLeniency = 30;
    if (giMechButtonSync > 10) giMechButtonSync = 10;
    if (giMechComboScaleFloor < 1) giMechComboScaleFloor = 1;
    if (giMechChipPercent < 0) giMechChipPercent = 0;
    if (giMechBufferHitstop) giMechNoRepeatFire = 1;   /* the longer window needs it */
}

/*
 * Per tick, at the start of vHitboxHandling: combo time, air hits and the time since the last
 * reaction, per player.
 */
void vMechTick(void)
{
    int i;
    kgtEngineObject *pSelf;

    vMechEnsureInit();
    for (i = 0; i < 8; i++) {
        pSelf = gkgtLoadedCharacter[i].pkgtoSelf;
        if (!gkgtLoadedCharacter[i].iOnlineState || !pSelf) {
            giMechComboTicks[i] = giMechAirHits[i] = giMechFreeTicks[i] = 0;
            continue;
        }
        switch (OBJ_FLAGS(pSelf) & 0xc) {
        case 8:         /* hit reaction */
            if (giMechComboTicks[i] < 100000)
                giMechComboTicks[i]++;
            giMechFreeTicks[i] = 0;
            break;
        case 0xc:       /* guarding */
            giMechComboTicks[i] = giMechAirHits[i] = giMechFreeTicks[i] = 0;
            break;
        default:
            giMechComboTicks[i] = giMechAirHits[i] = 0;
            if (giMechFreeTicks[i] < 100000)
                giMechFreeTicks[i]++;
            break;
        }
        if (giMechFreeTicks[i] > 40)
            giMechPressure[i] = 0;
        /* corner push-out: the attacker slides back (UMK3: 7 px a tick for a moment, then it eases off) */
        if (giMechPushT[i] > 0 && pSelf->iOpponentDowntimeInFrames == 0) {
            pSelf->iPosX += giMechPushX[i];
            if (--giMechPushT[i] < 8)
                giMechPushX[i] = giMechPushX[i] * 3 / 4;
        }
    }
}

/* the distance (pixels) from pObj to the screen edge at its back / in front of it */
static int iMechWallBehind(kgtEngineObject *pObj)
{
    int x = (pObj->iPosX >> 16) - giCameraX;    /* (screen x; the fighters are kept inside 50..590) */
    return (pObj->iPlayerLookingRight & 1) ? 590 - x : x - 50;
}

static int iMechWallNear(kgtEngineObject *pObj)
{
    int x = (pObj->iPosX >> 16) - giCameraX;
    return x - 50 < 590 - x ? x - 50 : 590 - x;
}

/*
 * A hit or a guard of pObj's attack on the player pTarget: UMK3's corner rule - after four hits /
 * guards in a row on an opponent near a wall the attacker is pushed back out (nobody stays trapped).
 */
void vMechCornerPressure(kgtEngineObject *pObj, kgtEngineObject *pTarget)
{
    int a, t = pTarget->iPlayerIdx & 7;
    if (!giMechCornerOut || pObj->iObjectType != PLAYER_ENGINE_OBJECT || pTarget->iObjectType != PLAYER_ENGINE_OBJECT)
        return;
    if (iMechWallNear(pTarget) > 140) {
        giMechPressure[t] = 0;
        return;
    }
    if (++giMechPressure[t] < 4)
        return;
    giMechPressure[t] = 0;
    a = pObj->iPlayerIdx & 7;
    /* away from the victim */
    giMechPushX[a] = (pObj->iPosX < pTarget->iPosX ? -6 : 6) << 16;
    giMechPushT[a] = 18;
}

/*
 * A guard that the chip damage iChip would KO through is no guard (UMK3: the block breaks and the
 * attack hits clean).
 */
int bMechBlockBreaks(kgt_character_struct *pTarget, int iChip)
{
    return giMechBlockBreak && iChip >= pTarget->iHealth && pTarget->iHealth > 0;
}

/* Kombat Kode: blocking disabled */
int bMechNoBlock(void)
{
    return giMechNoBlock;
}

/* Damage of a hit on an opponent already juggled in the air (bJuggled: airborne and in a hit reaction
   before this hit) */
int iMechJuggleDamage(int iDamage, int bJuggled)
{
    if (!bJuggled || giMechJugglePct >= 100)
        return iDamage;
    iDamage = iDamage * giMechJugglePct / 100;
    return iDamage < 1 ? 1 : iDamage;
}

/*
 * pObj's attack touches pTarget's throw box: may the throw not happen?  Kombat Kode "throwing
 * disabled"; UMK3's throw rules: the victim holding away escapes (a CPU by its level, at most 9%), and a
 * player with his back near a wall cannot throw.
 */
int bMechThrowRefused(kgtEngineObject *pObj, kgtEngineObject *pTarget)
{
    static kgtEngineObject *pRolled;
    static int iRolledSkill, bRolled;
    kgt_character_struct *t;
    int iIn;
    if (giMechNoThrows)
        return 1;
    if (!giMechThrowEscape || pObj->iObjectType != PLAYER_ENGINE_OBJECT || pTarget->iOpponentDowntimeInFrames == -1)
        return 0;
    t = &gkgtLoadedCharacter[pTarget->iPlayerIdx & 7];
    if (!gkgtLoadedCharacter[pObj->iPlayerIdx & 7].bCpuControlled && iMechWallBehind(pObj) < 60)
        return 1;
    if (t->bCpuControlled) {
        /* one roll per throw attempt */
        if (pRolled != pObj || iRolledSkill != pObj->iSkillIdx) {
            pRolled = pObj;
            iRolledSkill = pObj->iSkillIdx;
            bRolled = rand() % 1000 < t->iCpuLevel * 9 / 10;
        }
        return bRolled;
    }
    iIn = giInputBuffer[pTarget->iPlayerIdx & 7][giInputBufferPos];
    return (iIn & 1) && !(iIn & 2);     /* (facing-relative: 1 = away) */
}

/* The buffer tick of input-buffer slot iPos (at most 1023 ticks back). */
DWORD dwMechTickOfPos(int iPos)
{
    return gdwMechTick - (DWORD)((giInputBufferPos - iPos) & 0x3ff);
}

/* A command's skill was started: its last press is used up (giMechNoRepeatFire). */
void vMechCommitCommand(int iPlayer)
{
    giMechUsedCmd[iPlayer] = giMechCandCmd[iPlayer];
    gdwMechUsedTick[iPlayer] = gdwMechCandTick[iPlayer];
    giMechCommitSkill[iPlayer] = gpkgtCurrentEngineObject->iSkillIdx;
    gdwMechCommitTick[iPlayer] = gdwMechTick;
}

/* Does input word wInput (a command input) need two or more buttons? */
int bMechMultiButton(int wInput)
{
    wInput &= 0x3f0;
    return (wInput & (wInput - 1)) != 0;
}

/*
 * Button-sync grace (vProcessInputsIntoSkills, in an action): within giMechButtonSync ticks of a
 * command starting the current skill, a two-or-more-button command that has now been completed
 * (the second button came a tick or two late) replaces it.  Returns its skill or 0.
 */
int iMechButtonSyncGrace(int iPlayer)
{
    int iSkill, iLastCmd;

    if (giMechButtonSync <= 0 || gpkgtCurrentEngineObject->iSkillIdx != giMechCommitSkill[iPlayer]
        || gdwMechTick - gdwMechCommitTick[iPlayer] > (DWORD)giMechButtonSync)
        return 0;
    iLastCmd = gkgtLoadedCharacter[iPlayer].iLastCommandIdx;
    giMechOnlyMultiButton = 1;
    iSkill = iHandlePlayerCommandSequence(0);
    giMechOnlyMultiButton = 0;
    if (iSkill == 0 || iSkill == gpkgtCurrentEngineObject->iSkillIdx) {
        gkgtLoadedCharacter[iPlayer].iLastCommandIdx = iLastCmd;  /* no side effect when unused */
        return 0;
    }
    return iSkill;
}

/*
 * Button sync: are the buttons iButtons (two or more) all down at iPos, the last of them pressed at
 * iPos, and each of them pressed at most giMechButtonSync ticks earlier?
 */
int bMechButtonsTogether(const DWORD *pInputs, int iPos, int iButtons)
{
    int iBit, j;

    if (giMechButtonSync <= 0)
        return 0;
    if ((pInputs[iPos] & iButtons) != iButtons)
        return 0;
    if ((pInputs[(iPos - 1) & 0x3ff] & iButtons) == iButtons)
        return 0;       /* nothing new at this tick */
    for (iBit = 0x10; iBit <= 0x200; iBit <<= 1) {
        if (!(iButtons & iBit))
            continue;
        for (j = 0; j <= giMechButtonSync && (pInputs[(iPos - j - 1) & 0x3ff] & iBit); j++)
            ;
        if (j > giMechButtonSync)
            return 0;   /* held longer than the window: not part of this press */
    }
    return 1;
}

/* Global combo scaling: the attack power for the iCombo-th hit (0-based) when it reduces more than
   the character's own cCharacterRev (iScaled = the power after that reduction). */
int iMechScalePower(int iBase, int iScaled, int iCharRev, int iCombo)
{
    int iPct;

    if (giMechComboScaleStep <= 0 || giMechComboScaleStart <= 0 || iCombo < giMechComboScaleStart)
        return iScaled;
    iPct = 100 - iCombo * giMechComboScaleStep;
    if (iPct < giMechComboScaleFloor)
        iPct = giMechComboScaleFloor;
    if (iPct >= 100 - iCharRev * iCombo)
        return iScaled;             /* the character's own reduction is already as strong */
    iScaled = iBase * iPct / 100;
    return iScaled < 1 ? 1 : iScaled;
}

/* May pTarget (a player) not be hit now (juggle limit / hit cap)? */
int bMechRefuseHit(kgtEngineObject *pTarget)
{
    int i = pTarget->iPlayerIdx;

    if ((OBJ_FLAGS(pTarget) & 0xc) != 8 || pTarget->iOpponentDowntimeInFrames == -1)
        return 0;   /* not in a hit reaction, or held by a throw */
    if (giMechJuggleLimit > 0 && pTarget->iPosY < pTarget->iGroundY && giMechAirHits[i] >= giMechJuggleLimit)
        return 1;
    if (giMechComboMaxHits > 0 && gkgtLoadedCharacter[i].iComboCount >= giMechComboMaxHits)
        return 1;
    return 0;
}

/* Are pTarget's (a player) throw boxes off now (just out of a hit or guard reaction)? */
int bMechThrowProtected(kgtEngineObject *pTarget)
{
    if (giMechThrowProtect <= 0 || pTarget->iOpponentDowntimeInFrames == -1)
        return 0;
    return (OBJ_FLAGS(pTarget) & 8) || giMechFreeTicks[pTarget->iPlayerIdx] < giMechThrowProtect;
}

/* Is pAttacker a player high enough in the air for its attacks to be overheads? */
int bMechAirOverhead(kgtEngineObject *pAttacker)
{
    return giMechAirOverhead > 0 && pAttacker->iObjectType == PLAYER_ENGINE_OBJECT
        && pAttacker->iGroundY - pAttacker->iPosY >= (giMechAirOverhead << 16);
}

/* Does a guarding CPU pick the right guard against a high/low?  (No rand() call at 100, so the
   random sequence stays the original's.) */
int bMechCpuReadsMixup(void)
{
    return giMechCpuReadMixups >= 100 || rand() % 100 < giMechCpuReadMixups;
}

/* Chip damage after the settings; 0 = none. */
int iMechChip(kgt_character_struct *pTarget, int iDamage)
{
    if (giMechChipPercent != 100) {
        iDamage = iDamage * giMechChipPercent / 100;
        if (iDamage == 0 && giMechChipPercent > 0)
            iDamage = 1;
    }
    if (giMechChipNoKO && iDamage >= pTarget->iHealth)
        iDamage = pTarget->iHealth - 1;
    return iDamage;
}

/* Hitstun decay: extra image-wait units (100 = one tick) taken off per tick from a player in a
   long combo, so its hit reaction plays faster. */
int iMechHitstunExtra(kgtEngineObject *pObj)
{
    int i, iExtra;

    if (giMechHitstunDecayRate <= 0 || pObj->iObjectType != PLAYER_ENGINE_OBJECT || (OBJ_FLAGS(pObj) & 0xc) != 8)
        return 0;
    i = pObj->iPlayerIdx;
    if (gkgtLoadedCharacter[i].iHealth == 0 || giMechComboTicks[i] <= giMechHitstunDecayStart)
        return 0;
    iExtra = (giMechComboTicks[i] - giMechHitstunDecayStart) * giMechHitstunDecayRate / 100;
    return iExtra > 100 ? 100 : iExtra;
}

/* Round start of player iPlayer: no frozen ticks, no used-up press. */
void vMechResetPlayer(int iPlayer)
{
    vMemzero(gcMechFrozen[iPlayer], sizeof(gcMechFrozen[0]));
    giMechUsedCmd[iPlayer] = -1;
    giMechComboTicks[iPlayer] = giMechAirHits[iPlayer] = giMechFreeTicks[iPlayer] = 0;
    giMechPressure[iPlayer] = giMechPushT[iPlayer] = giMechPushX[iPlayer] = 0;
}
