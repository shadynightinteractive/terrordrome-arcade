/*
 * brain.c - TERRORDROME ARCADE: a reactive fighting brain for the CPU (on top of the game's own
 * random "CPU commands").
 *
 * The game's CPU picks preset input strings at random by distance, so it walks, blocks and fires
 * strings without looking at what the player does.  The brain watches the player every frame and
 * answers like a person would: it uppercuts jump-ins, punishes whiffed attacks, follows up hits,
 * throws or sweeps a blocking player, walks in to fight instead of drifting, backs off a knocked-down
 * player, and leaves the game's special-move strings to the original logic in between.  Reaction
 * time and how often it reacts follow the CPU level (operator difficulty, ladder position).
 *
 * The brain writes the same input bits a player's controller makes (facing-relative: 1 back,
 * 2 forward, 4 up, 8 down, 0x10-0x200 buttons) into the CPU's input buffer, one frame at a time.
 *
 * UMK3's drone ideas on top (MKDRONE.C):
 *   - every behaviour has its own chance by level (ask_mr_diff), dangerous tools gated at low levels;
 *   - it remembers the last six moves that hit it: a move that keeps working gets countered every time
 *     (react_jump_table / repeat_table) - the guard is taken and the recovery punished;
 *   - jump-ins answered by distance (uppercut close, standing fierce mid, a jump kick far); a player who
 *     keeps jumping in is answered every time (f_aabuse);
 *   - projectiles: jumped over from far, guarded close;
 *   - corners: out of its own corner, pressure on a cornered player;
 *   - spacing: walks back to its middle distance now and then (drone_zone), not with the clock low;
 *   - easy levels idle now and then (at most twice a round); a CPU far ahead eases off.
 */
#include "kgt.h"
#include <string.h>
#include <ctype.h>
#include <stdlib.h>
void vPlatLog(const char *szFmt, ...);

#define giInputBufferPos BSS(int, giInputBufferPos)
#define gkgtEngineObjects BSS(kgtEngineObject[1024], gkgtEngineObjects)
#define gkgtGameState BSS(kgtGameState, gkgtGameState)
#define giCameraX BSS(int, giCameraX)

#define B_BACK 1
#define B_FWD 2
#define B_UP 4
#define B_DOWN 8
#define HITQ 6

typedef struct Brain {
    int n, pos;                 /* the plan: n frames, at pos */
    DWORD a[48];
    int iCool;                  /* frames before the next decision */
    int iAirSeen, iRecSeen, iHitSeen, iAtkSeen; /* frame an opponent state was first seen, 0 none */
    int bOppWasAtk;
    int bAirAns, bHitAns, bRecAns;  /* decided once per situation: answer it or not */
    DWORD dwFrame;
    void *pOpp;
    int aiHitQ[HITQ], iHitQ;    /* the opponent's skills that hit it last (-1 none) */
    int iGuardT;                /* frames the guard is taken for sure (a learned move coming) */
    int iAtkSkill;              /* the opponent's attack skill being watched */
    int iJumps, iLastJump;      /* jump-ins in a row, a little apart at most (jump abuse) */
    int iProjSeen;              /* frame an incoming projectile was first seen */
    int iRound, iIdles;         /* idles this round (easy levels) */
} Brain;

static Brain gB[8];
int iArcadeBrainEnabled(void);
int iArcadeBrainLearns(void);

/* chances (percent) by level 0, 10 .. 100 */
static const int gaiAntiAir[11] = { 20, 25, 30, 40, 50, 60, 70, 78, 85, 90, 92 };
static const int gaiFollow[11]  = { 10, 15, 25, 35, 45, 55, 65, 72, 80, 85, 90 };
static const int gaiPunish[11]  = { 10, 15, 25, 35, 45, 55, 65, 72, 80, 88, 92 };
static const int gaiProj[11]    = { 15, 20, 30, 40, 50, 60, 68, 75, 82, 88, 92 };
static const int gaiCorner[11]  = {  5, 10, 15, 25, 35, 45, 55, 62, 70, 78, 85 };
/* hits by the same move (of the last six) after which it is countered every time */
static const int gaiRepeat[11]  = {  3,  3,  3,  3,  2,  2,  2,  2,  1,  1,  1 };

static int iByLevel(const int *a, int L)
{
    L = L < 0 ? 0 : (L > 100 ? 100 : L);
    return a[L / 10];
}

static const char *szSkill(kgt_character_struct *c, int i)
{
    if (!c->kgtCore.pSkillsAlloc || i < 0 || i >= c->kgtCore.iActionsCount)
        return "";
    return c->kgtCore.pSkillsAlloc[i].szName;
}

static int bHas(const char *s, const char *w)
{
    char low[40];
    int i;
    for (i = 0; i < 39 && s[i]; i++)
        low[i] = (char)tolower((unsigned char)s[i]);
    low[i] = 0;
    return strstr(low, w) != NULL;
}

static int bAttacking(kgtEngineObject *o)
{
    int i;
    for (i = 0; i < 20; i++)
        if (o->pAttackBoxes[i] && ((BYTE *)o->pAttackBoxes[i])[12])
            return 1;
    return 0;
}

static int bFree(kgt_character_struct *c, kgtEngineObject *o)
{
    int s = o->iSkillIdx;
    if (o->iOpponentDowntimeInFrames || o->iHitJunctionIdx || o->iPosY < o->iGroundY - 4 * 65536)
        return 0;
    return s == c->shSkillIdxStanding || s == c->shSkillIdxForward || s == c->shSkillIdxBackward
        || s == c->shSkillIdxCrouching || s == c->shSkillIdxMidCrouch || s == c->shSkillIdxStandFromCrouch
        || s == c->shSkillIdxTurnStanding || s == c->shSkillIdxTurnCrouching;
}

/* the button bits of the character's command named szName (its last used input), 0 none */
static DWORD dwButtons(kgt_character_struct *c, const char *szName)
{
    int i, k;
    for (i = 0; i < 100; i++) {
        kgtCharacterCommand *m = &c->kgtCommands[i];
        DWORD b = 0;
        if (!m->szName[0] || _stricmp(m->szName, szName) != 0)
            continue;
        for (k = 0; k < 10; k++)
            if (m->shCommandInputs[k] & 0x2000)
                b = m->shCommandInputs[k] & 0x3f0;
        return b;
    }
    return 0;
}

/* the plan's frame into the buffer, with the frames before it written behind (the game clears a CPU's
   buffer every frame, and its command reader looks back through the history) */
static void vFeed(Brain *b, int iPlayerIdx)
{
    int iPos = giInputBufferPos, k;
    for (k = b->pos; k >= 0; k--) {
        giInputBuffer[iPlayerIdx][iPos--] = b->a[k];
        if (iPos < 0) iPos = 0x3ff;
    }
    b->pos++;
}

static void vAdd(Brain *b, DWORD d, int iFrames)
{
    while (iFrames-- > 0 && b->n < 48)
        b->a[b->n++] = d;
}

/* a command's whole input (motion + buttons) into the plan, 2 frames an input */
static int bAddCommand(Brain *b, kgt_character_struct *c, const char *szPrefix)
{
    extern int giCpuDirTableA[16];
    int i, k;
    for (i = 0; i < 100; i++) {
        kgtCharacterCommand *m = &c->kgtCommands[i];
        if (!m->szName[0] || _strnicmp(m->szName, szPrefix, strlen(szPrefix)) != 0)
            continue;
        for (k = 0; k < 10; k++) {
            int w = (WORD)m->shCommandInputs[k];
            if (!(w & 0x2000))
                continue;
            vAdd(b, (DWORD)giCpuDirTableA[w & 0xf] | (w & 0x3f0), 2);
        }
        return 1;
    }
    return 0;
}

/* the game's own command picker (strings, specials) only runs when the brain lets it */
static int iYield(kgt_character_struct *c)
{
    c->iCpuCommandTimer = 1;            /* (the picker counts it down to 0 and picks this frame) */
    return 0;
}

static int iHold(kgt_character_struct *c)
{
    if (c->iCpuCommandTimer < 2)
        c->iCpuCommandTimer = 2;
    return 0;
}

/* how many of the last hits on the CPU were by skill iSkill */
static int iHitsBy(Brain *b, int iSkill)
{
    int k, n = 0;
    for (k = 0; k < HITQ; k++)
        if (b->aiHitQ[k] == iSkill)
            n++;
    return n;
}

static void vBrainReset(Brain *b, void *pOpp)
{
    int k;
    memset(b, 0, sizeof(*b));
    b->pOpp = pOpp;
    for (k = 0; k < HITQ; k++)
        b->aiHitQ[k] = -1;
    b->iAtkSkill = -1;
}

/* battle.c: the CPU in slot iVictim was hit (not guarded) by pAttacker - a player, or one of its
   objects (a projectile: remembered as 0x10000) */
void vArcadeBrainHit(int iVictim, kgtEngineObject *pAttacker)
{
    Brain *b;
    if (iVictim < 0 || iVictim > 7 || !pAttacker || !gkgtLoadedCharacter[iVictim].bCpuControlled)
        return;
    b = &gB[iVictim];
    if (b->pOpp == NULL)
        return;
    if (pAttacker->iObjectType == PLAYER_ENGINE_OBJECT)
        b->aiHitQ[b->iHitQ++ % HITQ] = pAttacker->iSkillIdx;
    else
        b->aiHitQ[b->iHitQ++ % HITQ] = 0x10000;
}

/* battle.c: does the CPU in slot iSlot guard for sure now (it expects the attack)? */
int iArcadeBrainGuard(int iSlot)
{
    return iSlot >= 0 && iSlot < 8 && gB[iSlot].iGuardT > 0 && iArcadeBrainEnabled();
}

/* the nearest attacking object of player iOwner flying at o; its distance in *pDist */
static kgtEngineObject *pIncoming(kgtEngineObject *o, int iOwner, int *pDist)
{
    kgtEngineObject *p, *pBest = NULL;
    int i, d, dBest = 100000;
    for (i = 0, p = gkgtEngineObjects; i < 1024; i++, p++) {
        if (p->iJumpIdx != READ_SCRIPT || p->iObjectType != STORY_ENGINE_OBJECT || p->iPlayerIdx != iOwner)
            continue;
        if (abs(p->iXMomentum) < 0x10000 || !bAttacking(p))
            continue;
        if ((p->iXMomentum > 0) != (o->iPosX > p->iPosX))
            continue;               /* (flying away) */
        d = abs(o->iPosX - p->iPosX) >> 16;
        if (d < dBest) {
            dBest = d;
            pBest = p;
        }
    }
    *pDist = dBest;
    return pBest;
}

/* pixels from o to the screen edge behind it */
static int iWallBehind(kgtEngineObject *o)
{
    int x = (o->iPosX >> 16) - giCameraX;
    return (o->iPlayerLookingRight & 1) ? 590 - x : x - 50;
}

/* returns 1 when the brain gave the CPU its input this frame */
int iArcadeBrain(int iPlayerIdx)
{
    kgt_character_struct *c = &gkgtLoadedCharacter[iPlayerIdx], *e;
    kgtEngineObject *o = c->pkgtoSelf, *eo, *pProj;
    Brain *b = &gB[iPlayerIdx & 7];
    int L, iReact, iChance, dx, bAir, bHit, bDown, bAtk, bGuard, bBusy, r, iProjD = 0, bLearn, bEase;
    int bNewAir, bNewAtk;
    const char *szE;
    DWORD P, K, F, LO;

    if (!iArcadeBrainEnabled() || !o || !c->pNearestEnemy)
        return 0;
    eo = c->pNearestEnemy;
    e = &gkgtLoadedCharacter[eo->iPlayerIdx & 7];
    b->dwFrame++;
    if (b->pOpp != eo)
        vBrainReset(b, eo);
    if (b->iRound != gkgtGameState.iCurrentRound) {
        b->iRound = gkgtGameState.iCurrentRound;
        b->iIdles = b->iJumps = 0;
    }
    if (b->iGuardT > 0)
        b->iGuardT--;
    /* a plan running: feed it */
    if (b->pos < b->n) {
        vFeed(b, iPlayerIdx);
        c->iCpuCommandIdx = 0;
        return 1;
    }
    b->n = b->pos = 0;

    L = c->iCpuLevel;
    bLearn = iArcadeBrainLearns();
    iReact = 26 - L / 5;                 /* frames: 26 (level 0) .. 6 (level 100) */
    iChance = 30 + L * 6 / 10;           /* percent: 30 .. 90 */
    /* far ahead: it eases off (UMK3's Kahn when the fight is a joke) */
    bEase = c->iLifeMax > 0 && e->iLifeMax > 0 && c->iHealth * 100 / c->iLifeMax - e->iHealth * 100 / e->iLifeMax > 50;
    if (bEase)
        iChance /= 2;
    dx = abs(eo->iPosX - o->iPosX) >> 16;
    szE = szSkill(e, eo->iSkillIdx);
    bAir = eo->iPosY < eo->iGroundY - 8 * 65536;
    bHit = bHas(szE, "hit") || bHas(szE, "dizzy") || bHas(szE, "grabbed");
    bDown = bHas(szE, "fall") || bHas(szE, "lay") || bHas(szE, "get up") || bHas(szE, "getup");
    bAtk = !bHit && !bDown && bAttacking(eo);
    bGuard = bHas(szE, "guard") || bHas(szE, "gaurd");
    bBusy = !bHit && !bDown && !bGuard && !bAir && !bFree(e, eo);

    if (bDown) bAir = 0;               /* (a knocked-down fall is no jump-in) */
    bNewAir = bAir && !b->iAirSeen;
    bNewAtk = bAtk && (!b->iAtkSeen || eo->iSkillIdx != b->iAtkSkill);
    /* when things were first seen (the reaction time counts from there); whether to answer them is
       decided once, at that moment, by the level - each kind of answer with its own chance */
    if (bNewAir) {
        int k = iByLevel(gaiAntiAir, L);
        if (bEase) k /= 2;
        b->bAirAns = rand() % 100 < k;
        /* jump-ins in a row (each within about a second of the last): answered every time */
        if (bLearn) {
            b->iJumps = (int)b->dwFrame - b->iLastJump < 120 ? b->iJumps + 1 : 1;
            b->iLastJump = (int)b->dwFrame;
            if (b->iJumps >= 3)
                b->bAirAns = 1;
        }
    }
    if (bHit && !b->iHitSeen) b->bHitAns = rand() % 100 < iByLevel(gaiFollow, L) / (bEase ? 2 : 1);
    b->iAirSeen = bAir ? (b->iAirSeen ? b->iAirSeen : (int)b->dwFrame) : 0;
    b->iHitSeen = bHit ? (b->iHitSeen ? b->iHitSeen : (int)b->dwFrame) : 0;
    b->iAtkSeen = bAtk ? (bNewAtk ? (int)b->dwFrame : b->iAtkSeen) : 0;
    /* a move that keeps hitting it: from now on it is expected - guarded, then punished */
    if (bNewAtk) {
        b->iAtkSkill = eo->iSkillIdx;
        if (bLearn && iHitsBy(b, eo->iSkillIdx) >= iByLevel(gaiRepeat, L)) {
            b->iGuardT = 40;
            if (bAir)
                b->bAirAns = 1;
            if (getenv("TD_BRAIN_LOG"))
                vPlatLog("BRAIN learned '%s' (%d hits)", szE, iHitsBy(b, eo->iSkillIdx));
        }
    }
    /* recovery: was attacking, the attack is over, still not free */
    if (bBusy && !bAtk && b->bOppWasAtk) {
        b->iRecSeen = (int)b->dwFrame;
        b->bRecAns = rand() % 100 < iByLevel(gaiPunish, L) / (bEase ? 2 : 1)
            || (bLearn && b->iAtkSkill >= 0 && iHitsBy(b, b->iAtkSkill) >= iByLevel(gaiRepeat, L));
    }
    if (!bBusy)
        b->iRecSeen = 0;
    b->bOppWasAtk = bAtk;
    /* a projectile coming */
    pProj = pIncoming(o, eo->iPlayerIdx, &iProjD);
    if (!pProj || iProjD > 300)
        b->iProjSeen = 0;
    else if (!b->iProjSeen) {
        b->iProjSeen = (int)b->dwFrame;
        if (rand() % 100 >= iByLevel(gaiProj, L) && !(bLearn && iHitsBy(b, 0x10000) >= iByLevel(gaiRepeat, L)))
            b->iProjSeen = -1;          /* (not answered) */
    }

    if (b->iCool > 0)
        b->iCool--;
    if (c->iCpuCommandIdx && !(bAir && b->bAirAns))
        return 0;                       /* (one of the game's own strings / specials running) */
    if (b->iCool > 0 && !(bAir && b->bAirAns) && !(b->iProjSeen > 0))
        return iHold(c);
    if (!bFree(c, o))
        return iHold(c);

    P = dwButtons(c, "punch");
    K = dwButtons(c, "kick");
    F = dwButtons(c, "fierce");
    LO = dwButtons(c, "low");
    if (!P) P = 0x80;
    if (!F) F = 0x20;
    if (!K) K = 0x10;
    if (!LO) LO = 0x100;
    r = rand() % 100;

    /* 1. a jump-in: answered by the distance - uppercut close, a standing fierce further out, a jump
          kick to meet it far away */
    if (bAir && b->bAirAns && (int)b->dwFrame - b->iAirSeen >= iReact / 2 && dx < 220) {
        if (dx < 110) {
            vAdd(b, B_DOWN, 4);
            vAdd(b, B_DOWN | F, 2);
            vAdd(b, B_DOWN, 8);
        } else if (dx < 160) {
            vAdd(b, 0, 2);
            vAdd(b, F, 2);
            vAdd(b, 0, 10);
        } else {
            vAdd(b, B_UP, 3);
            vAdd(b, 0, 10);
            vAdd(b, K, 2);
            vAdd(b, 0, 12);
        }
        b->bAirAns = 0;
        b->iCool = 30;
    }
    /* 2. a projectile: over it from far, guard it close */
    else if (b->iProjSeen > 0 && (int)b->dwFrame - b->iProjSeen >= iReact / 3) {
        if (iProjD > 110 && rand() % 2) {
            vAdd(b, B_UP | B_FWD, 3);
            vAdd(b, 0, 20);
        } else {
            b->iGuardT = 30;
            vAdd(b, 0, 12);
        }
        b->iProjSeen = -1;
        b->iCool = 12;
    }
    /* 3. a knocked-down player: don't run into the wake-up, keep a little distance */
    else if (bDown) {
        if (dx < 90) vAdd(b, B_BACK, 10);
        else if (dx > 170) vAdd(b, B_FWD, 12);
        b->iCool = 10 + rand() % 20;
    }
    /* 4. the player got hit: follow up while he reels */
    else if (bHit && b->bHitAns && (int)b->dwFrame - b->iHitSeen <= 30 && dx < 110) {
        vAdd(b, P, 2); vAdd(b, 0, 6);
        vAdd(b, P, 2); vAdd(b, 0, 6);
        vAdd(b, B_DOWN, 3); vAdd(b, B_DOWN | F, 2);
        b->bHitAns = 0;
        b->iCool = 26;
    }
    /* 5. a whiffed / finished attack: punish it */
    else if (b->iRecSeen && b->bRecAns && (int)b->dwFrame - b->iRecSeen >= iReact / 3 && dx < 130) {
        if (dx < 75) { vAdd(b, B_DOWN, 3); vAdd(b, B_DOWN | F, 2); }
        else { vAdd(b, B_FWD, 4); vAdd(b, B_FWD | F, 2); }
        b->bRecAns = 0;
        b->iCool = 20;
    }
    /* 6. an attack coming: stand (or crouch) and let the guard take it, no walking off */
    else if (bAtk && dx < 140) {
        vAdd(b, (rand() % 3) ? 0 : B_DOWN, 10);
        b->iCool = 4;
    }
    /* 7. its back to the wall with the player on it: out of the corner (over him, or hit out) */
    else if (iWallBehind(o) < 60 && dx < 120 && r < iByLevel(gaiCorner, L)) {
        if (L >= 30 && rand() % 2) {
            vAdd(b, B_UP | B_FWD, 3);
            vAdd(b, 0, 16);
            vAdd(b, F, 2);
            vAdd(b, 0, 10);
        } else {
            vAdd(b, F, 2);
            vAdd(b, 0, 8);
        }
        b->iCool = 18;
    }
    /* 8. the player turtles: throw him or go low (no throws at the easiest levels) */
    else if (bGuard && dx < 85 && r < iChance) {
        if (!(L >= 20 && rand() % 2 && bAddCommand(b, c, "grab"))) {
            vAdd(b, B_DOWN, 3); vAdd(b, B_DOWN | LO, 2);
        }
        b->iCool = 24;
    }
    /* 9. close: fight (pokes, a low, a throw now and then); a cornered player gets more of it */
    else if (dx < 95) {
        int iFight = iWallBehind(eo) < 70 ? iChance + 25 : iChance + 5;
        if (r >= iFight) {
            b->iCool = 12 + rand() % 12;
            return iYield(c);           /* (the game's own strings / specials) */
        }
        switch (rand() % 5) {
        case 0: vAdd(b, P, 2); vAdd(b, 0, 6); vAdd(b, K, 2); break;
        case 1: vAdd(b, B_DOWN, 3); vAdd(b, B_DOWN | LO, 2); break;
        case 2: if (L < 20 || !bAddCommand(b, c, "grab")) vAdd(b, F, 2); break;
        case 3: vAdd(b, F, 2); break;
        default: vAdd(b, iWallBehind(eo) < 70 ? 0 : B_BACK, 8); break;    /* (a step out) */
        }
        b->iCool = 16 + iReact / 2;
    }
    /* 10. mid range: footsies; now and then back to its own distance (not with the clock running out);
           the easy levels stand around a little (twice a round at most) */
    else if (dx < 210) {
        int bClockLow = gkgtGameState.iGameTimerInFrames > 0 && gkgtGameState.iGameTimerInFrames < 30 * 100;
        if (L < 40 && b->iIdles < 2 && r < 12) {
            b->iIdles++;
            vAdd(b, 0, 40 + rand() % 40);
        } else if (L >= 40 && !bClockLow && dx < 170 && r < 18) {
            vAdd(b, B_BACK, 12 + rand() % 8);
        }
        else if (r < 35) vAdd(b, B_FWD, 14 + rand() % 10);
        else if (r < 50 && dx < 150) { vAdd(b, B_DOWN, 3); vAdd(b, B_DOWN | LO, 2); }
        else if (r < 62) { vAdd(b, B_UP | B_FWD, 3); vAdd(b, 0, 14); vAdd(b, F, 2); vAdd(b, 0, 12); }
        else { b->iCool = 12 + rand() % 12; return iYield(c); }   /* (the game's own specials) */
        b->iCool = 10 + iReact / 2;
    }
    /* 11. far: come in (or leave it to the projectiles / specials) */
    else {
        if (L < 40 && b->iIdles < 2 && r < 10) { b->iIdles++; vAdd(b, 0, 40 + rand() % 40); }
        else if (r < 45) vAdd(b, B_FWD, 24);
        else if (r < 58) { vAdd(b, B_UP | B_FWD, 3); vAdd(b, 0, 14); vAdd(b, F, 2); vAdd(b, 0, 12); }
        else { b->iCool = 12 + rand() % 12; return iYield(c); }
        b->iCool = 8;
    }
    if (b->n == 0)
        return iHold(c);
    {
        static int iLog = -1;
        if (iLog < 0) iLog = getenv("TD_BRAIN_LOG") != NULL;
        if (iLog)
            vPlatLog("BRAIN f%u dx%d L%d opp'%s' air%d hit%d down%d atk%d guard%d rec%d proj%d plan%d:%x,%x,%x,%x,%x",
                b->dwFrame, dx, L, szE, bAir, bHit, bDown, bAtk, bGuard, b->iRecSeen != 0, iProjD, b->n,
                b->a[0], b->a[b->n > 4 ? 4 : 0], b->a[b->n > 8 ? 8 : 0], b->a[b->n > 12 ? 12 : 0], b->a[b->n - 1]);
    }
    vFeed(b, iPlayerIdx);
    c->iCpuCommandIdx = 0;
    return 1;
}
