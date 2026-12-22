#include "Game/VRAM.h"
#include "Game/MEMPACK.h"
#include "Game/GAMELOOP.h"
#include "Game/FONT.h"
#include "Game/HASM.h"
#include "Game/PSX/MAIN.h"

BlockVramEntry vramBlockList[90];

short M_TrackClutUpdate;

long numOfBlocksUsed;

BlockVramEntry TerrainVramBlock;

BlockVramEntry *usedVramBlocks;

BlockVramEntry *openVramBlocks;

long VRAM_NeedToUpdateMorph = 0;

static inline long VRAM_GetDispPage()
{
    return (gameTrackerX.gameData.asmData.dispPage ^ 1) << 8;
}

void VRAM_InitVramBlockCache()
{
    int i;

    openVramBlocks = NULL;
    usedVramBlocks = NULL;

    numOfBlocksUsed = 0;

    for (i = 89; i >= 0; i--)
    {
        vramBlockList[i].flags = 0;
    }

    VRAM_InsertFreeVram(512, 240 + 16, 512, 240 + 16, 1);

    VRAM_InitMorphPalettes();
}

void VRAM_EnableTerrainArea()
{
    VRAM_InsertFreeVram(512, 0, 512, 240 + 16, 0);
}

void VRAM_DisableTerrainArea()
{
    VRAM_DeleteFreeVram(512, 0, 512, 240 + 16);
}

int VRAM_ConcatanateMemory(BlockVramEntry *curBlock)
{
    BlockVramEntry *nextBlock;

    while (curBlock != NULL)
    {
        nextBlock = curBlock->next;

        while (nextBlock != NULL)
        {
            if ((curBlock->x == nextBlock->x) && (curBlock->w == nextBlock->w))
            {
                if ((curBlock->y >> 8) == (nextBlock->y >> 8))
                {
                    if ((curBlock->y + curBlock->h) == nextBlock->y)
                    {
                        curBlock->h += nextBlock->h;

                        VRAM_DeleteFreeBlock(nextBlock);

                        nextBlock->flags = 0;
                        return 1;
                    }

                    if ((nextBlock->y + nextBlock->h) == curBlock->y)
                    {
                        nextBlock->h += curBlock->h;

                        VRAM_DeleteFreeBlock(curBlock);

                        curBlock->flags = 0;
                        return 1;
                    }
                }
            }

            if ((curBlock->y == nextBlock->y) && (curBlock->h == nextBlock->h))
            {
                if (((curBlock->x + curBlock->w) == nextBlock->x) && ((!(curBlock->x & 0x3F)) || ((curBlock->w + nextBlock->w) < 65)))
                {
                    curBlock->w += nextBlock->w;

                    VRAM_DeleteFreeBlock(nextBlock);

                    nextBlock->flags = 0;
                    return 1;
                }

                if (((nextBlock->x + nextBlock->w) == curBlock->x) && ((!(nextBlock->x & 0x3F)) || ((curBlock->w + nextBlock->w) < 65)))
                {
                    nextBlock->w += curBlock->w;

                    VRAM_DeleteFreeBlock(curBlock);

                    curBlock->flags = 0;
                    return 1;
                }
            }

            nextBlock = nextBlock->next;
        }

        curBlock = curBlock->next;
    }

    return 0;
}

void VRAM_GarbageCollect()
{
    while (VRAM_ConcatanateMemory(openVramBlocks) == 1);
}

int VRAM_InsertFreeBlock(BlockVramEntry *block)
{
    BlockVramEntry *next;
    BlockVramEntry *prev;

    prev = NULL;

    if (block == NULL)
    {
        return 0;
    }

    next = openVramBlocks;

    while (next != NULL)
    {
        if (next->area >= block->area)
        {
            break;
        }

        prev = next;
        next = prev->next;
    }

    if (prev == NULL)
    {
        block->next = openVramBlocks;

        openVramBlocks = block;
    }
    else
    {
        block->next = next;
        prev->next = block;
    }

    VRAM_GarbageCollect();

    return 1;
}

void VRAM_DeleteFreeBlock(BlockVramEntry *block)
{
    BlockVramEntry *next;
    BlockVramEntry *prev;

    next = openVramBlocks;
    prev = NULL;

    if (block != NULL)
    {
        while (block != next)
        {
            if (next != NULL)
            {
                prev = next;
                next = prev->next;

                if (block != next)
                {
                    continue;
                }
            }

            if (block != next)
            {
                return;
            }
        }

        if (prev == NULL)
        {
            openVramBlocks = block->next;
        }
        else
        {
            prev->next = block->next;
        }
    }
}

void VRAM_InsertUsedBlock(BlockVramEntry *block)
{
    if (block != NULL)
    {
        if (usedVramBlocks == NULL)
        {
            usedVramBlocks = block;
        }
        else
        {
            block->next = usedVramBlocks;

            usedVramBlocks = block;
        }
    }
}

void VRAM_DeleteUsedBlock(BlockVramEntry *block)
{
    BlockVramEntry *next;
    BlockVramEntry *prev;

    next = usedVramBlocks;
    prev = NULL;

    while (block != next)
    {
        if (next != NULL)
        {
            prev = next;
            next = prev->next;

            if (block != next)
            {
                continue;
            }
        }

        if (block != next)
        {
            return;
        }
    }

    if (prev == NULL)
    {
        usedVramBlocks = block->next;
    }
    else
    {
        prev->next = block->next;
    }
}

BlockVramEntry *VRAM_GetOpenBlock()
{
    int i;

    for (i = 0; i < 90; i++)
    {
        if (vramBlockList[i].flags == 0)
        {
            return &vramBlockList[i];
        }
    }

    return NULL;
}

int VRAM_DeleteFreeVram(short x, short y, short w, short h)
{
    BlockVramEntry *prev;
    BlockVramEntry *vblock;
    BlockVramEntry *nextVBlock;
    BlockVramEntry *blockLists[2] = {
        openVramBlocks, usedVramBlocks
    };
    int i;
    int delCount;

    delCount = 0;

    for (i = 0; i < 2; i++)
    {
        vblock = blockLists[i];

        prev = NULL;

        while (vblock != NULL)
        {
            nextVBlock = vblock->next;

            if ((vblock->x >= x) && ((x + w) >= (vblock->x + vblock->w)) && (vblock->y >= y)
            && ((y + h) >= (vblock->y + vblock->h)))
            {
                vblock->flags = 0;

                if (prev == NULL)
                {
                    if (i == 0)
                    {
                        openVramBlocks = nextVBlock;
                    }
                    else
                    {
                        usedVramBlocks = nextVBlock;
                    }
                }
                else
                {
                    prev->next = nextVBlock;
                }

                delCount++;
            }
            else
            {
                prev = vblock;
            }

            vblock = nextVBlock;
        }
    }

    return delCount;
}

int VRAM_InsertFreeVram(short x, short y, short w, short h, short flags)
{
    BlockVramEntry *useBlock;

    if (((x & 0x3F)) && (w > (64 - ((x & 0x3F)))))
    {
        useBlock = VRAM_GetOpenBlock();

        useBlock->next = NULL;
        useBlock->flags = flags;
        useBlock->time = 0;

        useBlock->x = x;
        useBlock->y = y;
        useBlock->w = 64;

        useBlock->w -= ((x & 0x3F));

        useBlock->h = h;

        useBlock->area = useBlock->w * h;

        VRAM_InsertFreeBlock(useBlock);

        useBlock = VRAM_GetOpenBlock();

        useBlock->next = NULL;
        useBlock->flags = flags;
        useBlock->time = 0;

        useBlock->x = x + 64;

        useBlock->x -= ((x & 0x3F));

        useBlock->y = y;

        useBlock->w = w - 64;

        useBlock->w += ((x & 0x3F));

        useBlock->h = h;

        useBlock->area = useBlock->w * useBlock->h;

        VRAM_InsertFreeBlock(useBlock);
    }
    else
    {
        useBlock = VRAM_GetOpenBlock();

        useBlock->next = NULL;
        useBlock->flags = flags;
        useBlock->time = 0;

        useBlock->x = x;
        useBlock->y = y;
        useBlock->w = w;
        useBlock->h = h;

        useBlock->area = w * h;

        VRAM_InsertFreeBlock(useBlock);
    }

    return 1;
}

BlockVramEntry *VRAM_CheckVramSlot(short *x, short *y, short w, short h, short type, short startY)
{
    BlockVramEntry *vblock;
    short hldx;
    short hldy;
    short hldw;
    short hldh;
    long fits;
    long offset;
    BlockVramEntry *vblockright;
    long offsetright;
    BlockVramEntry *bestBlock; // not from debug symbols
    long bestOffset;           // not from debug symbols
    long bestWDiff;            // not from debug symbols
    long bestHDiff;            // not from debug symbols

    fits = 2;

    bestBlock  = NULL;
    bestOffset = 0;

    vblockright = NULL;
    offsetright = 0;

    bestHDiff = 9999;
    bestWDiff = 9999;

    for (vblock = openVramBlocks; vblock != NULL; vblock = vblock->next)
    {
        if (((vblock->w >= w) && (vblock->h >= h) && ((vblock->w - w) <= bestWDiff)) && ((startY == -1) || ((vblock->y >= startY) && (vblock->y < (startY + 256)))))
        {
            int newx;

            if ((vblock->w - w) != bestWDiff)
            {
                offset = 0;
            }
            else if ((vblock->h - h) < bestHDiff)
            {
                offset = 0;
            }
            else
            {
                continue;
            }

            newx = 64 - (vblock->x & 0x3F);

            if (!(vblock->x & 0x3F))
            {
                fits = 0;

                bestBlock  = vblock;
                bestOffset = 0;

                bestWDiff = vblock->w - w;
                bestHDiff = vblock->h - h;
            }
            else if (newx >= w)
            {
                if (!(vblock->x & 0xF))
                {
                    fits = 0;

                    bestBlock  = vblock;
                    bestOffset = 0;

                    bestWDiff = vblock->w - w;
                    bestHDiff = vblock->h - h;
                }
                else
                {
                    offset = 16 - (vblock->x & 0xF);

                    if (((64 - ((vblock->x + offset) & 0x3F)) >= w) && ((vblock->w - offset) >= w))
                    {
                        fits = 0;

                        bestBlock  = vblock;
                        bestOffset = offset;

                        bestWDiff = vblock->w - w;
                        bestHDiff = vblock->h - h;
                    }
                }
            }
            else if (fits != 0)
            {
                offset = newx;

                if ((vblock->w - offset) >= w)
                {
                    fits = 1;

                    vblockright = vblock;
                    offsetright = offset;

                    bestWDiff = vblock->w - w;
                    bestHDiff = vblock->h - h;
                }
            }
        }

        if ((bestWDiff == 0) && (bestHDiff == 0))
        {
            break;
        }
    }

    if (fits == 0)
    {
        offset = bestOffset;
        vblock = bestBlock;

        if (offset != 0)
        {
            VRAM_InsertFreeVram(vblock->x, vblock->y, offset, vblock->h, vblock->flags);

            vblock->x += offset;
            vblock->w -= offset;
        }
    }

    if (((vblock == NULL) && (vblockright != NULL)) && (fits == 1))
    {
        vblock = vblockright;

        VRAM_InsertFreeVram(vblock->x, vblock->y, offsetright, vblock->h, vblock->flags);

        fits = 0;

        vblock->x += offsetright;
        vblock->w -= offsetright;
    }

    if ((vblock != NULL) && (fits == 0))
    {
        hldx = vblock->x;
        hldy = vblock->y;
        hldw = vblock->w;
        hldh = vblock->h;

        VRAM_DeleteFreeBlock(vblock);

        vblock->next = 0;

        vblock->flags = 1;

        vblock->type = type;

        vblock->w = w;
        vblock->h = h;

        VRAM_InsertUsedBlock(vblock);

        *x = vblock->x;
        *y = vblock->y;

        if (hldw == w)
        {
            if (hldh != h)
            {
                VRAM_InsertFreeVram(hldx, hldy + h, w, hldh - h, 1);
            }
        }
        else if (hldh == h)
        {
            VRAM_InsertFreeVram(hldx + w, hldy, hldw - w, hldh, 1);
        }
        else
        {
            VRAM_InsertFreeVram(hldx + w, hldy,     hldw - w, hldh,     1);
            VRAM_InsertFreeVram(hldx,     hldy + h, w,        hldh - h, 1);
        }
    }

    return vblock;
}

void VRAM_ClearVramBlock(BlockVramEntry *block)
{
    if (block != NULL)
    {
        VRAM_DeleteUsedBlock(block);

        VRAM_InsertFreeBlock(block);
    }
}

// Weak match. This one is for the permuter (83% match)
#ifndef NON_MATCHING
INCLUDE_ASM("asm/nonmatchings/Game/VRAM", AdjustVramCoordsObject);
#else
void AdjustVramCoordsObject(int oldx, int oldy, int newx, int newy, Object *object)
{
    TextureMT3 *texture;
	int oldclutxoffset;
	int oldclutyoffset;
	int newclut;
	int d;
	int oldtpagexoffset;
	int oldtpageyoffset;
	int newtpage;
	Model *model;
	short diffy;
	short diffx;

    diffx = (newx & 0x3F) - (oldx & 0x3F);
    diffy = (newy & 0xFF) - (oldy & 0xFF);

    for (d = 0; d < object->numModels; d++)
    {
        model = object->modelList[d];

        if (model->startTextures != NULL)
        {
            for (texture = model->startTextures; texture < model->endTextures; texture++)
            {
                oldclutxoffset = (newx & ~0xF) + (((texture->clut & 0x3F) << 4) - (oldx & ~0xF));
                oldclutyoffset =  newy         +  ((texture->clut         >> 6) -  oldy);

                newclut  = getClut(oldclutxoffset, oldclutyoffset);
                newtpage = texture->tpage;

                oldtpagexoffset = (newx & ~0x3F) + (((newtpage & 0xF)  << 6) - (oldx & ~0x3F));
                oldtpageyoffset =  newy          + (((newtpage & 0x10) << 4) - (oldy & ~0xFF));

                texture->v0 += diffy;
                texture->v2 += diffy;
                texture->v1 += diffy;

                texture->u0 += diffx << (2 - ((newtpage >> 7) & 0x3));
                texture->u1 += diffx << (2 - ((newtpage >> 7) & 0x3));
                texture->u2 += diffx << (2 - ((newtpage >> 7) & 0x3));

                newtpage = (newtpage & 0x1E0) | getTPage(0, 0, oldtpagexoffset, oldtpageyoffset);

                texture->tpage = newtpage;
                texture->clut  = newclut;
            }
        }
    }
}
#endif

BlockVramEntry *VRAM_InsertionSort(BlockVramEntry *rootNode, BlockVramEntry *newBlock, int pack_type)
{
    BlockVramEntry *prev;
    BlockVramEntry *next;

    prev = NULL;
    next = rootNode;

    if (pack_type == 0)
    {
        while ((next != NULL) && (newBlock->area < next->area))
        {
            prev = next;
            next = next->next;
        }
    }
    else
    {
        while ((next != NULL) && ((newBlock->w < next->w) || ((newBlock->w == next->w) && (newBlock->h < next->h))))
        {
            prev = next;
            next = next->next;
        }
    }

    if (prev == NULL)
    {
        newBlock->next = rootNode;

        rootNode = newBlock;
    }
    else
    {
        newBlock->next = next;

        prev->next = newBlock;
    }

    return rootNode;
}

void VRAM_ClearVram()
{
    BlockVramEntry *vblock; // not from debug symbols
    BlockVramEntry *next;   // not from debug symbols

    for (vblock = usedVramBlocks; vblock != NULL; vblock = next)
    {
        next = vblock->next;

        VRAM_ClearVramBlock(vblock);
    }
}

#define VRAM_NEW_X(block) (((short *)&(block)->ID)[0]) 
#define VRAM_NEW_Y(block) (((short *)&(block)->ID)[1]) 
#define VRAM_BLOCK_ADDED 5 

BlockVramEntry *VRAM_RearrangeVramsLayer(int whichLayer, short *AddX, short *AddY, short AddW, short AddH, short AddType, short AddStartY)
{
    BlockVramEntry *vblock;
    BlockVramEntry *sortedBlocks;
    BlockVramEntry *curBlock;
    BlockVramEntry *savedVramBlocksPTR[48];
    BlockVramEntry savedVramBlocks[48];
    RECT vramLoc;
    long numBlocks;
    long d;
    short x;
    short y;
    short dispYPos;
    BlockVramEntry *result; // not from debug symbols
    int fitted;             // not from debug symbols
    int cleared;            // not from debug symbols
    int clearedWithAdd;     // not from debug symbols
    int type;               // not from debug symbols

    result = NULL;

    numBlocks = 0;

    if ((gameTrackerX.gameFlags & 0x8000000))
    {
        GAMELOOP_Set_Pause_Redraw();
    }

    for (vblock = usedVramBlocks; vblock != NULL; vblock = vblock->next)
    {
        if ((whichLayer == 0) && (vblock->y < 256))
        {
            savedVramBlocksPTR[numBlocks] = vblock;
            savedVramBlocks[numBlocks++]  = *vblock;
        }

        if ((whichLayer != 0) && (vblock->y >= 256))
        {
            savedVramBlocksPTR[numBlocks] = vblock;
            savedVramBlocks[numBlocks++]  = *vblock;
        }
    }

    if (numBlocks > 0)
    {
        int startY;

        if (whichLayer == 0)
        {
            vramLoc.x = 512;
            vramLoc.y = 0;
            vramLoc.w = 512;
            vramLoc.h = 256;

            startY = vramLoc.y;
        }
        else
        {
            vramLoc.x = 512;
            vramLoc.y = 256;
            vramLoc.w = 512;
            vramLoc.h = 256;

            startY = vramLoc.y;
        }

        do
        {
            while (CheckVolatile(gameTrackerX.drawTimerReturn) != 0);
        } while (CheckVolatile(gameTrackerX.reqDisp) != 0);

        dispYPos = VRAM_GetDispPage();

        MoveImage(&vramLoc, 0, dispYPos);

        cleared = 0;

        sortedBlocks = NULL;

        DrawSync(0);

        for (d = 0; d < numBlocks; d++)
        {
            VRAM_ClearVramBlock(savedVramBlocksPTR[d]);

            savedVramBlocks[d].next = NULL;
            savedVramBlocks[d].area = savedVramBlocks[d].w * savedVramBlocks[d].h;

            sortedBlocks = VRAM_InsertionSort(sortedBlocks, &savedVramBlocks[d], 0);
        }

        if (AddX != NULL)
        {
            vblock = VRAM_CheckVramSlot(AddX, AddY, AddW, AddH, AddType, AddStartY);

            savedVramBlocksPTR[numBlocks] = vblock;
            savedVramBlocks[numBlocks]    = *vblock;

            VRAM_ClearVramBlock(savedVramBlocksPTR[numBlocks]);

            savedVramBlocks[numBlocks].next = NULL;
            savedVramBlocks[numBlocks].type = VRAM_BLOCK_ADDED;
            savedVramBlocks[numBlocks].area = savedVramBlocks[numBlocks].w * savedVramBlocks[numBlocks].h;

            sortedBlocks = VRAM_InsertionSort(sortedBlocks, &savedVramBlocks[numBlocks++], 0);
        }

        clearedWithAdd = 0;

        do
        {
            result = NULL;

            fitted = 1;

            for (curBlock = sortedBlocks; curBlock != NULL; curBlock = curBlock->next)
            {
                short newX; // not from debug symbols
                short newY; // not from debug symbols

                if (curBlock->type == VRAM_BLOCK_ADDED)
                {
                    if (clearedWithAdd == 1)
                    {
                        continue;
                    }

                    type = AddType;
                }
                else
                {
                    type = curBlock->type;
                }

                x = curBlock->x;
                y = curBlock->y;

                vblock = VRAM_CheckVramSlot(&x, &y, curBlock->w, curBlock->h, type, (short)startY);

                if (curBlock->type == VRAM_BLOCK_ADDED)
                {
                    *AddX = x;
                    *AddY = y;

                    result = vblock;
                }

                if (vblock == NULL)
                {
                    fitted = 0;

                    if (cleared == 0)
                    {
                        VRAM_ClearVram();

                        cleared = 1;

                        sortedBlocks = NULL;

                        for (d = 0; d < numBlocks; d++)
                        {
                            savedVramBlocks[d].next = NULL;

                            sortedBlocks = VRAM_InsertionSort(sortedBlocks, &savedVramBlocks[d], 1);
                        }

                        break;
                    }
                    else if ((AddX != NULL) && (clearedWithAdd == 0))
                    {
                        VRAM_ClearVram();

                        clearedWithAdd = 1;
                        cleared        = 0;

                        sortedBlocks = NULL;

                        result = NULL;

                        for (d = 0; d < numBlocks; d++)
                        {
                            savedVramBlocks[d].next = NULL;

                            sortedBlocks = VRAM_InsertionSort(sortedBlocks, &savedVramBlocks[d], 0);
                        }

                        break;
                    }
                }

                if (curBlock->type == 2)
                {
                    curBlock->udata.streamObject->vramBlock = vblock;

                    vblock->udata = curBlock->udata;
                }

                newX = x;
                newY = y;

                VRAM_NEW_X(curBlock) = newX;
                VRAM_NEW_Y(curBlock) = newY;
            }
        } while (fitted == 0);

        for (curBlock = sortedBlocks; curBlock != NULL; curBlock = curBlock->next)
        {
            vramLoc.x = curBlock->x;
            vramLoc.y = curBlock->y;
            vramLoc.w = curBlock->w;
            vramLoc.h = curBlock->h;

            vramLoc.x -= 512;

            if (whichLayer == 0)
            {
                vramLoc.y += dispYPos;
            }
            else
            {
                vramLoc.y += (short)(dispYPos - 256);
            }

            x = VRAM_NEW_X(curBlock);
            y = VRAM_NEW_Y(curBlock);

            if (curBlock->type != VRAM_BLOCK_ADDED)
            {
                MoveImage(&vramLoc, x, y);

                DrawSync(0);
            }

            switch (curBlock->type)
            {
            case 1:
                break;
            case 2:
                AdjustVramCoordsObject(curBlock->x, curBlock->y, x, y, curBlock->udata.streamObject->object);
                break;
            case 3:
                fontTracker.font_vramX = x;
                fontTracker.font_vramY = y;

                fontTracker.font_tpage = getTPage(0, 0, x, y);

                fontTracker.font_vramU = (x & 63) << 2;
                fontTracker.font_vramV = y & 255;

                fontTracker.font_clut = getClut(x, y + 126);

                SpecialFogClut = getClut(x, y + 127);
                break;
            }
        }
    }

    DrawSync(0);

    return result;
}

void VRAM_TransferBufferToVram(void *dataPtr, long dataSize, short status, void *data1, void *data2)
{
    VramBuffer *vramControl;
    RECT rect;
    long *nextOTag;
    long *drawTimerReturn;
    short temp, temp2, temp3; // not from decls.h

    nextOTag = (long *)BreakDraw();

    DrawSync(0);

    drawTimerReturn = gameTrackerX.drawTimerReturn;

    gameTrackerX.drawTimerReturn = NULL;

    vramControl = (VramBuffer *)data1;

    if (vramControl != NULL)
    {
        if (!(vramControl->flags & 0x1))
        {
            vramControl->flags |= 0x1;

            dataPtr = (char *)dataPtr + 36; // sizeof?
            dataSize -= 36;
        }

        if (vramControl->lengthOfLeftOverData != 0)
        {
            temp = (vramControl->w * 2) - vramControl->lengthOfLeftOverData;

            if (dataSize < temp)
            {
                memcpy((char *)vramControl->lineOverFlow + vramControl->lengthOfLeftOverData, dataPtr, dataSize);

                vramControl->lengthOfLeftOverData += (short)dataSize;

                dataSize = 0;
            }
            else
            {
                memcpy((char *)vramControl->lineOverFlow + vramControl->lengthOfLeftOverData, dataPtr, temp);

                dataPtr = (char *)dataPtr + temp;
                dataSize -= temp;

                vramControl->lengthOfLeftOverData += temp;

                rect.x = vramControl->x;
                rect.y = vramControl->y + vramControl->yOffset;
                rect.w = vramControl->w;
                rect.h = 1;

                vramControl->yOffset++;

                LoadImage(&rect, (u_long *)vramControl->lineOverFlow);

                vramControl->lengthOfLeftOverData = 0;
            }
        }

        if (dataSize > 0)
        {
            temp2 = (short)(dataSize / (vramControl->w * 2));
            temp3 = vramControl->w * (temp2 << 1);

            rect.x = vramControl->x;
            rect.y = vramControl->y + vramControl->yOffset;
            rect.w = vramControl->w;
            rect.h = temp2;

            LoadImage(&rect, (u_long *)dataPtr);

            vramControl->yOffset += temp2;

            dataSize -= temp3;
            dataPtr = (char *)dataPtr + temp3;

            if (dataSize > 0)
            {
                memcpy((char *)vramControl->lineOverFlow + vramControl->lengthOfLeftOverData, dataPtr, dataSize);

                vramControl->lengthOfLeftOverData += (short)dataSize;
            }
        }

        if (status == 1 && data2 != NULL && ((ObjectTracker *)data2)->objectStatus == OBJECTTRACKER_LOADING_VRAM)
        {
            ((ObjectTracker *)data2)->objectStatus = OBJECTTRACKER_USED;
        }
    }

    DrawSync(0);

    gameTrackerX.drawTimerReturn = drawTimerReturn;

    if ((nextOTag != 0) && ((intptr_t)nextOTag != -1))
    {
        DrawOTag((u_long *)nextOTag);
    }
}

void VRAM_LoadReturn(void *dataPtr, void *data1, void *data2)
{
    (void)dataPtr;
    (void)data2;
    MEMPACK_Free((char *)data1);
}

long VRAM_GetObjectVramSpace(VramSize *vramSize, ObjectTracker *objectTracker)
{
    RECT rect;
    long result;
    BlockVramEntry *lastVramBlockUsed;

    result = 1;

    rect.x = vramSize->x + 512;
    rect.y = vramSize->y;
    rect.w = vramSize->w;
    rect.h = vramSize->h;

    lastVramBlockUsed = VRAM_CheckVramSlot(&rect.x, &rect.y, rect.w, rect.h, 2, 256);

    if (lastVramBlockUsed == NULL)
    {
        lastVramBlockUsed = VRAM_RearrangeVramsLayer(result, &rect.x, &rect.y, rect.w, rect.h, 2, 256);

        if (lastVramBlockUsed == NULL)
        {
            lastVramBlockUsed = VRAM_CheckVramSlot(&rect.x, &rect.y, rect.w, rect.h, 2, 256);

            result = lastVramBlockUsed != NULL;
        }
    }

    objectTracker->vramBlock = lastVramBlockUsed;

    if (lastVramBlockUsed != NULL)
    {
        lastVramBlockUsed->udata.streamObject = objectTracker;
    }

    return result;
}

void VRAM_InitMorphPalettes()
{
}

void VRAM_UpdateMorphPalettes()
{
}

void MORPH_ChangeAreaPalettes(long time)
{
    (void)time;
}
