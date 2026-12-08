#include "Game/PSX/AADLIB.h"
#include "Game/PSX/AADSEQEV.h"
#include "Game/PSX/AADSFX.h"
#include "Game/HASM.h"
#include "Game/LOAD3D.h"
#include "Game/SOUND.h"

unsigned long aadGp __attribute__((section(".data"))) = 0;

static unsigned short aadHblanksPerUpdate[4] = {262, 131, 312, 156};

static unsigned long aadUpdateRate[4] = {0x411AAAAB, 0x208D5555, 0x4E200000, 0x27100000};

AadMemoryStruct *aadMem = NULL;

static int gDefragRequest = 0;

static unsigned long __hblankEvent;

static unsigned char *smfDataPtr;

static unsigned long smfBytesLeft;

static AadDynamicSfxLoadInfo *smfInfo;

int gSramFullAlarm;

int gSramTotalUsed;

int gSramTotalFree;

int gSramUsedBlocks;

int gSramLargestFree;

int gSramFreeBlocks;

unsigned long aadGetMemorySize(AadInitAttr *attributes)
{
    return (1488 * attributes->numSlots) + 7304;
}

int aadInit(AadInitAttr *attributes, unsigned char *memoryPtr)
{
    AadSequenceSlot *slot;
    unsigned long size;
    int slotNumber;
    int i;

    aadGp = GetGp();

    EnterCriticalSection();

    size = aadGetMemorySize(attributes);

    aadMem = (AadMemoryStruct *)memoryPtr;

    if (aadMem == NULL)
    {
        return 0x1009;
    }
    else
    {
        memset(memoryPtr, 0, size);

        if (attributes->nonBlockLoadProc == NULL || attributes->nonBlockBufferedLoadProc == NULL || attributes->memoryMallocProc == NULL)
        {
            return 0x1008;
        }

        aadMem->nonBlockLoadProc = attributes->nonBlockLoadProc;
        aadMem->nonBlockBufferedLoadProc = attributes->nonBlockBufferedLoadProc;

        aadMem->memoryMallocProc = attributes->memoryMallocProc;
        aadMem->memoryFreeProc = attributes->memoryFreeProc;

        memset(aadMem->sfxToneMasterList, 255, sizeof(aadMem->sfxToneMasterList));
        memset(aadMem->sfxWaveMasterList, 255, sizeof(aadMem->sfxWaveMasterList));

        aadMem->nextSramDescIndex = 1;

        aadMem->sramDescriptorTbl->waveID = 32768;

        aadMem->sramDescriptorTbl->address = 514;

        aadMem->firstSramBlockDescIndex = 0;

        aadMem->sramDescriptorTbl->size = 37336;

        aadMem->sramDescriptorTbl->prevIndex = 255;
        aadMem->sramDescriptorTbl->nextIndex = 255;

        aadPurgeLoadQueue();

        SpuInit();

        SpuSetCommonMasterVolume(0, 0);

        for (slotNumber = 0; slotNumber < attributes->numSlots; slotNumber++)
        {
            slot = aadMem->sequenceSlots[slotNumber] = &((AadSequenceSlot *)&aadMem[1])[slotNumber]; // TODO: doesn't look very natural, reverify

            slot->thisSlotNumber = slotNumber;

            slot->sequenceNumberAssigned = 255;

            slot->slotID = slotNumber * 16;
            slot->slotVolume = MAX_RAW_VOLUME;
            slot->slotPan = 63;

            slot->masterVolPtr = &aadMem->musicMasterVol;

            for (i = 0; i < 16; i++)
            {
                slot->currentProgram[i] = 255;

                slot->volume[i] = MAX_RAW_VOLUME;

                slot->panPosition[i] = 63;

                slot->pitchWheel[i] = 8192;
            }

            slot->selectedSlotPtr = slot;
            slot->selectedSlotNum = slotNumber;
        }

        aadMem->sfxSlot.handleCounter = 12345;

        aadMem->sfxSlot.sfxVolume = MAX_RAW_VOLUME;

        aadMem->numSlots = attributes->numSlots & 0xFF;

        aadMem->updateMode = attributes->updateMode & 0xFF;

        aadMem->sfxMasterVol = MAX_RAW_VOLUME;
        aadMem->musicMasterVol = MAX_RAW_VOLUME;

        aadMem->endSequenceCallback = NULL;
        aadMem->controller11Callback = NULL;

        for (i = 0; i < 24; i++)
        {
            aadMem->synthVoice[i].voiceMask = 1 << i;
            aadMem->synthVoice[i].voiceID = 255;
            aadMem->synthVoice[i].voiceNum = i;
        }

        aadMem->voiceKeyOffRequest = 0;
        aadMem->voiceKeyOnRequest = 0;
        aadMem->voiceReverbRequest = 0;

        if (aadMem->updateMode < 4)
        {
            aadInstallUpdateFunc(aadSlotUpdateWrapper, aadHblanksPerUpdate[aadMem->updateMode]);
        }

        aadMem->flags = 0;

        ExitCriticalSection();
    }

    return 0;
}

void aadInstallUpdateFunc(long (*updateFuncPtr)(), int hblanksPerUpdate)
{
    EnterCriticalSection();

    __hblankEvent = OpenEvent(0xF2000001, 2, 4096, updateFuncPtr);

    EnableEvent(__hblankEvent);

    SetRCnt(0xF2000001, hblanksPerUpdate, 4096);

    StartRCnt(0xF2000001);

    ExitCriticalSection();
}

void aadInitVolume()
{
    aadMem->masterVolume = 0;

    SpuSetCommonCDMix(0);
    SpuSetCommonMasterVolume(0, 0);
}

void aadSetMasterVolume(int volume)
{
    aadMem->masterVolume = (short)volume;

    SpuSetCommonMasterVolume(volume, volume);
}

void aadStartMasterVolumeFade(int targetVolume, int volumeStep, void (*fadeCompleteCallback)())
{
    aadMem->masterVolFader.volumeStep = volumeStep;

    aadMem->masterVolFader.targetVolume = targetVolume;

    aadMem->masterVolFader.fadeCompleteCallback = fadeCompleteCallback;
}

void aadSetSfxMasterVolume(int volume)
{
    aadMem->sfxMasterVol = volume & 0xFF;
}

void aadSetMusicMasterVolume(int volume)
{
    int slotNumber;

    aadMem->musicMasterVol = volume;

    for (slotNumber = 0; slotNumber < aadMem->numSlots; slotNumber++)
    {
        aadUpdateSlotVolPan(aadMem->sequenceSlots[slotNumber]);
    }
}

void aadStartMusicMasterVolFade(int targetVolume, int volumeStep, void (*fadeCompleteCallback)())
{
    aadMem->musicMasterVolFader.volumeStep = volumeStep;

    aadMem->musicMasterVolFader.targetVolume = targetVolume;

    aadMem->musicMasterVolFader.fadeCompleteCallback = fadeCompleteCallback;
}

void aadShutdown()
{
    EnterCriticalSection();

    StopRCnt(0xF2000001);

    DisableEvent(__hblankEvent);

    CloseEvent(__hblankEvent);

    aadMem->flags |= 0x2;

    ExitCriticalSection();

    SpuSetKey(0, 0xFFFFFF);

    SpuClearReverbWorkArea(aadGetReverbMode());

    SpuQuit();

    aadMem = NULL;
}

long aadSlotUpdateWrapper()
{
    unsigned long curGp;

    curGp = GetGp();

    SetGp(aadGp);

    aadSlotUpdate();

    SetGp(curGp);

    return 0;
}

void aadSlotUpdate()
{
    AadSequenceSlot *slot;
    AadSeqEvent *seqEventPtr;
    int slotNumber;
    int i;
    int fadeComplete;
    int track;
    int newVol;
    int slotDone;

    if (aadMem == NULL)
    {
        return;
    }

    if (!(aadMem->flags & 0x2))
    {
        unsigned long vmask;

        SpuGetAllKeysStatus(aadMem->voiceStatus);

        i = 0;

        vmask = 1;

        for (; i < 24; i++)
        {
            if (aadMem->voiceStatus[i] == 3)
            {
                aadMem->voiceKeyOffRequest |= vmask;
            }
            else if (((aadMem->voiceKeyOffRequest & vmask)) && ((aadMem->voiceStatus[i] == 0) || (aadMem->voiceStatus[i] == 2)))
            {
                aadMem->voiceKeyOffRequest &= ~vmask;
            }

            vmask <<= 1;
        }

        if (!(aadMem->flags & 0x4))
        {
            for (slotNumber = 0; slotNumber < aadMem->numSlots; slotNumber++)
            {
                slot = aadMem->sequenceSlots[slotNumber];

                if (((slot->status & 0x1)) && (!(slot->slotFlags & 0x1)))
                {
                    slot->tempo.currentTick += slot->tempo.ticksPerUpdate;
                    slot->tempo.currentError += slot->tempo.errorPerUpdate;

                    if (slot->tempo.currentError >= slot->tempo.tickTimeFixed)
                    {
                        slot->tempo.currentError -= slot->tempo.tickTimeFixed;

                        slot->tempo.currentTick++;
                    }

                    for (slotDone = 0; slotDone == 0; )
                    {
                        for (track = 0; track < 16; track++)
                        {
                            if (slot->sequencePosition[track] == NULL)
                            {
                                break;
                            }

                            while (slot->eventsInQueue[track] < 3)
                            {
                                if (aadQueueNextEvent(slot, track) != 0)
                                {
                                    break;
                                }
                            }
                        }

                        slotDone = 1;

                        for (track = 0; track < 16; track++)
                        {
                            if (slot->sequencePosition[track] == NULL)
                            {
                                break;
                            }

                            while (slot->eventsInQueue[track] != 0)
                            {
                                seqEventPtr = &slot->eventQueue[slot->eventOut[track]][track];

                                if ((slot->tempo.currentTick < (seqEventPtr->deltaTime + slot->lastEventExecutedTime[track])) || (seqEventPtr->deltaTime > 1000000))
                                {
                                    break;
                                }

                                slot->lastEventExecutedTime[track] += seqEventPtr->deltaTime;

                                slot->eventsInQueue[track]--;
                                slot->eventOut[track]++;

                                if (slot->eventOut[track] == 4)
                                {
                                    slot->eventOut[track] = 0;
                                }

                                aadExecuteEvent(seqEventPtr, slot);

                                slotDone = 0;
                            }
                        }
                    }
                }
            }
        }

        while (aadMem->sfxSlot.commandsInQueue != 0)
        {
            newVol = 32;

            aadExecuteSfxCommand(&aadMem->sfxSlot.commandQueue[aadMem->sfxSlot.commandOut]);

            aadMem->sfxSlot.commandsInQueue--;

            if (++aadMem->sfxSlot.commandOut == newVol)
            {
                aadMem->sfxSlot.commandOut = 0;
            }
        }

        aadMem->voiceKeyOffRequest &= ~aadMem->voiceKeyOnRequest;

        if (aadMem->voiceKeyOffRequest != 0)
        {
            SpuSetKey(0, aadMem->voiceKeyOffRequest);
        }

        SpuSetReverbVoice(1, aadMem->voiceReverbRequest);
        SpuSetReverbVoice(0, ~aadMem->voiceReverbRequest);

        if (aadMem->voiceKeyOnRequest != 0)
        {
            SpuSetKey(1, aadMem->voiceKeyOnRequest);

            aadMem->voiceKeyOnRequest = 0;
        }
    }


    if (aadMem->masterVolFader.volumeStep != 0)
    {
        fadeComplete = 0;

        newVol = aadMem->masterVolume;

        newVol += aadMem->masterVolFader.volumeStep;

        if (aadMem->masterVolFader.volumeStep < 0)
        {
            fadeComplete = newVol < aadMem->masterVolFader.targetVolume;
        }
        else if (newVol > aadMem->masterVolFader.targetVolume)
        {
            fadeComplete = 1;
        }

        if (fadeComplete != 0)
        {
            newVol = aadMem->masterVolFader.targetVolume;

            aadMem->masterVolFader.volumeStep = 0;

            if (aadMem->masterVolFader.fadeCompleteCallback != NULL)
            {
                aadMem->masterVolFader.fadeCompleteCallback();
            }
        }

        aadSetMasterVolume(newVol);
    }

    if ((aadMem->musicMasterVolFader.volumeStep != 0) && (!(aadMem->updateCounter & 0x1)))
    {
        fadeComplete = 0;

        newVol = aadMem->musicMasterVol;

        newVol += aadMem->musicMasterVolFader.volumeStep;

        if (aadMem->musicMasterVolFader.volumeStep < 0)
        {
            fadeComplete = newVol <= aadMem->musicMasterVolFader.targetVolume;
        }
        else if (newVol >= aadMem->musicMasterVolFader.targetVolume)
        {
            fadeComplete = 1;
        }

        if (fadeComplete != 0)
        {
            newVol = aadMem->musicMasterVolFader.targetVolume;

            aadMem->musicMasterVolFader.volumeStep = 0;

            if (aadMem->musicMasterVolFader.fadeCompleteCallback != NULL)
            {
                aadMem->musicMasterVolFader.fadeCompleteCallback();
            }
        }

        aadSetMusicMasterVolume(newVol);
    }

    aadMem->updateCounter++;
}

unsigned long aadCreateFourCharID(char a, char b, char c, char d)
{
    return d | (c << 8) | (b << 16) | (a << 24);
}

int aadLoadDynamicSoundBank(char *sndFileName, char *smpFileName, int dynamicBankIndex, int loadOption, void (*retProc)())
{
    struct AadDynamicBankLoadInfo *info = &aadMem->dynamicBankLoadInfo;
    int i;
    for (i = 0; i < 2; i++)
    {
        if (aadMem->dynamicBankStatus[i] == 1)
        {
            return 0x1006;
        }
    }

    if (dynamicBankIndex >= 2)
    {
        return 0x1005;
    }

    if (aadMem->dynamicBankStatus[dynamicBankIndex] == 2 && aadMem->dynamicSoundBankData[dynamicBankIndex] != NULL)
    {
        aadFreeDynamicSoundBank(dynamicBankIndex);
    }

    aadMem->dynamicBankStatus[dynamicBankIndex] = 1;

    strncpy(info->sndFileName, sndFileName, sizeof(info->sndFileName) - 1);
    strncpy(info->smpFileName, smpFileName, sizeof(info->smpFileName) - 1);
    info->dynamicBankIndex = dynamicBankIndex;
    info->loadOption = loadOption;
    info->userCallbackProc = retProc;
    info->flags = 0;

    aadMem->nonBlockLoadProc(sndFileName, (void *)&aadLoadDynamicSoundBankReturn, info, NULL, (void **)&aadMem->dynamicSoundBankData[dynamicBankIndex], 4);

    return 0;
}

void aadLoadDynamicSoundBankReturn(void *loadedDataPtr, void *data, void *data2)
{
    int dynamicBankIndex;
    int error;

    (void)data2;

    dynamicBankIndex = ((AadDynamicBankLoadInfo *)data)->dynamicBankIndex;

    error = aadOpenDynamicSoundBank((unsigned char *)loadedDataPtr, dynamicBankIndex);

    if (error != 0)
    {
        aadMem->dynamicBankStatus[dynamicBankIndex] = (error | 0x80) & 0xFF;

        if (aadMem->dynamicSoundBankData[dynamicBankIndex] != NULL)
        {
            aadMem->memoryFreeProc((char *)aadMem->dynamicSoundBankData[dynamicBankIndex]);

            aadMem->dynamicSoundBankData[dynamicBankIndex] = NULL;
        }

        if (((AadDynamicBankLoadInfo *)data)->userCallbackProc != NULL)
        {
            ((AadDynamicBankLoadInfo *)data)->userCallbackProc(dynamicBankIndex & 0xFFFF, error);
        }
    }
    else
    {
        aadMem->nonBlockBufferedLoadProc(((AadDynamicBankLoadInfo *)data)->smpFileName, (void *)aadLoadDynamicSoundBankReturn2, data, NULL);
    }
}

void aadLoadDynamicSoundBankReturn2(void *loadedDataPtr, long loadedDataSize, unsigned int status, void *data1, void *data2)
{
    unsigned long *dataPtr;
    AadDynamicBankLoadInfo *info;
    int dynamicBankIndex;
    int error;
    short temp;         // not from decls.h
    unsigned int temp2; // not from decls.h

    (void)data2;

    temp = status;

    info = data1;

    error = temp < 256;

    dynamicBankIndex = info->dynamicBankIndex;

    temp2 = status << 16;

    if (error == 0)
    {
        if (!(info->flags & 0x2))
        {
            info->flags |= 0x2;

            error = (temp2 >> 24) | 0x80;

            aadMem->dynamicBankStatus[dynamicBankIndex] = error;

            if (aadMem->dynamicSoundBankData[dynamicBankIndex] != NULL)
            {
                aadMem->memoryFreeProc(aadMem->dynamicSoundBankData[dynamicBankIndex]);

                aadMem->dynamicSoundBankData[dynamicBankIndex] = NULL;
            }

            if (info->userCallbackProc != NULL)
            {
                info->userCallbackProc(dynamicBankIndex, temp);
            }
        }
    }
    else
    {
        dataPtr = loadedDataPtr;

        if (!(info->flags & 0x1))
        {
            dataPtr++;

            info->flags |= 0x1;

            info->sramDataSize = *dataPtr++;

            loadedDataSize -= 8;

            switch (info->loadOption)
            {
            case 0:
            default:
                info->nextSramAddr = 302800;
                break;
            case 1:
                info->nextSramAddr = (524288 - aadGetReverbSize()) - info->sramDataSize;
                break;
            }

            aadMem->dynamicSoundBankSramData[dynamicBankIndex] = info->nextSramAddr;
        }

        aadWaitForSramTransferComplete();

        SpuSetTransferStartAddr(info->nextSramAddr);

        SpuWrite((unsigned char *)dataPtr, loadedDataSize);

        info->nextSramAddr += loadedDataSize;

        if (temp == 1)
        {
            int i;

            for (i = 0; i < aadMem->dynamicSoundBankHdr[dynamicBankIndex]->numWaves; i++)
            {
                aadMem->dynamicWaveAddr[dynamicBankIndex][i] += aadMem->dynamicSoundBankSramData[dynamicBankIndex];
            }

            aadMem->dynamicBankStatus[dynamicBankIndex] = 2;

            if (info->userCallbackProc != NULL)
            {
                info->userCallbackProc(dynamicBankIndex & 0xFFFF, 0);
            }
        }
    }
}

int aadFreeDynamicSoundBank(int dynamicBankIndex)
{
    if (dynamicBankIndex >= 2)
    {
        return 0x1005;
    }

    if (aadMem->dynamicBankStatus[dynamicBankIndex] != 2)
    {
        return 0x1007;
    }

    if (aadMem->dynamicSoundBankData[dynamicBankIndex] == NULL)
    {
        return 0x1007;
    }

    aadMem->dynamicBankStatus[dynamicBankIndex] = 0;

    aadMem->memoryFreeProc(aadMem->dynamicSoundBankData[dynamicBankIndex]);

    aadMem->dynamicSoundBankData[dynamicBankIndex] = NULL;

    return 0;
}

int aadOpenDynamicSoundBank(unsigned char *soundBank, int dynamicBankIndex)
{
    AadSoundBankHdr *soundBankHdr;
    AadProgramAtr *programAtr;
    AadToneAtr *toneAtr;
    unsigned long *waveAddr;
    unsigned long *sequenceOffsetTbl;
    unsigned long *sequenceLabelOffsetTbl;
    unsigned char *sequenceBase;
    int i;

    if (dynamicBankIndex >= 2)
    {
        return 4101;
    }

    soundBankHdr = (AadSoundBankHdr *)soundBank;

    if (soundBankHdr->bankID != aadCreateFourCharID('a', 'S', 'N', 'D'))
    {
        return 4097;
    }

    if (soundBankHdr->bankVersion != 262)
    {
        return 4098;
    }

    programAtr = (AadProgramAtr *)((char *)soundBankHdr + soundBankHdr->headerSize);
    toneAtr = (AadToneAtr *)&programAtr[soundBankHdr->numPrograms];

    waveAddr = (unsigned long *)&toneAtr[soundBankHdr->numTones];

    sequenceOffsetTbl = &waveAddr[soundBankHdr->numWaves];
    sequenceLabelOffsetTbl = &sequenceOffsetTbl[soundBankHdr->numSequences];

    sequenceBase = (unsigned char *)&sequenceLabelOffsetTbl[soundBankHdr->numLabels];

    aadMem->dynamicSoundBankHdr[dynamicBankIndex] = soundBankHdr;

    aadMem->dynamicProgramAtr[dynamicBankIndex] = programAtr;
    aadMem->dynamicToneAtr[dynamicBankIndex] = toneAtr;

    aadMem->dynamicWaveAddr[dynamicBankIndex] = waveAddr;

    aadMem->dynamicSequenceAddressTbl[dynamicBankIndex] = (unsigned char **)sequenceOffsetTbl;
    aadMem->dynamicSequenceLabelOffsetTbl[dynamicBankIndex] = sequenceLabelOffsetTbl;

    for (i = 0; i < soundBankHdr->numSequences; i++)
    {
        aadMem->dynamicSequenceAddressTbl[dynamicBankIndex][i] = &sequenceBase[sequenceOffsetTbl[i]];
    }

    return 0;
}

int aadLoadDynamicSfx(char *fileName, long directoryID, long flags)
{
    AadDynamicLoadRequest *loadReq;

    if (aadMem->numLoadReqsQueued < 16)
    {
        loadReq = &aadMem->loadRequestQueue[aadMem->nextLoadReqIn];

        loadReq->type = AAD_DYNAMIC_SFX_LOAD_REQ;

        loadReq->handle = (aadMem->nextFileHandle++ & 0x3FFF) | 0x4000;

        loadReq->directoryID = directoryID;

        loadReq->flags = flags;

        strncpy(loadReq->fileName, fileName, sizeof(loadReq->fileName) - 1);

        aadMem->nextLoadReqIn = (aadMem->nextLoadReqIn + 1) & 0xF;

        aadMem->numLoadReqsQueued++;

        return loadReq->handle;
    }

    return 0;
}

int aadFreeDynamicSfx(int handle)
{
    AadDynamicLoadRequest *loadReq;
    int i;

    for (i = aadMem->nextLoadReqOut; i != aadMem->nextLoadReqIn; i = (i + 1) & 0xF)
    {
        loadReq = &aadMem->loadRequestQueue[i];

        if (loadReq->type == AAD_DYNAMIC_SFX_LOAD_REQ && loadReq->handle == handle)
        {
            loadReq->type = AAD_DYNAMIC_SFX_DUMMY_REQ;
            return 0;
        }
    }

    if (aadMem->numLoadReqsQueued >= 16)
    {
        return 0x100F;
    }
    else
    {
        loadReq = &aadMem->loadRequestQueue[(aadMem->nextLoadReqOut - 1) & 0xF];

        aadMem->nextLoadReqOut = (aadMem->nextLoadReqOut - 1) & 0xF;

        loadReq->type = AAD_DYNAMIC_SFX_FREE_REQ;

        loadReq->handle = handle;

        aadMem->numLoadReqsQueued++;
    }

    return 0;
}

void aadRelocateMusicMemoryBegin()
{
    aadMem->flags |= 0x2;
}

void aadRelocateMusicMemoryEnd(MemHeader *newAddress, int offset, char *oldAddress)
{
	int bank; 
    int i;                 // not from decls.h
    char *end;             // not from decls.h
    AadSynthVoice *voice;  // not from decls.h
    AadSoundBankHdr *temp; // not from decls.h

	for (bank = 0; bank < 2; bank++)
	{
		if ((unsigned char*)oldAddress == aadMem->dynamicSoundBankData[bank])
		{
            int slotNumber;        
            int i;                    
            AadSoundBankHdr *bankHdr; 
            
			aadMem->dynamicSoundBankData[bank] = (unsigned char*)((char*)aadMem->dynamicSoundBankData[bank] + offset);
			aadMem->dynamicProgramAtr[bank]    = (AadProgramAtr*)((char*)aadMem->dynamicProgramAtr[bank] + offset);
			aadMem->dynamicToneAtr[bank]       = (AadToneAtr*)((char*)aadMem->dynamicToneAtr[bank] + offset);
            
			bankHdr = aadMem->dynamicSoundBankHdr[bank];
            bankHdr = (AadSoundBankHdr*)((char*)bankHdr + offset);
            
			aadMem->dynamicSoundBankHdr[bank]       = bankHdr;
			aadMem->dynamicWaveAddr[bank]           = (unsigned long*)((char*)aadMem->dynamicWaveAddr[bank] + offset);
			aadMem->dynamicSequenceAddressTbl[bank] = (unsigned char**)((char*)aadMem->dynamicSequenceAddressTbl[bank] + offset);

			temp = bankHdr;

			for (i = 0; i < temp->numSequences; i++)
			{
				aadMem->dynamicSequenceAddressTbl[bank][i] += offset;
			}

			aadMem->dynamicSequenceLabelOffsetTbl[bank] = (unsigned long*)((char*)aadMem->dynamicSequenceLabelOffsetTbl[bank] + offset);

			for (slotNumber = 0; slotNumber < aadMem->numSlots; slotNumber++)
			{
                AadSequenceSlot *slot; 
                
				slot = aadMem->sequenceSlots[slotNumber];

				if ((slot->sequenceNumberAssigned != 255) && (slot->sequenceAssignedDynamicBank == bank))
				{
                    int track; 
                    
					for (track = 0; track < 16; track++)
					{
						if (slot->sequencePosition[track] != NULL)
						{
							slot->sequencePosition[track] += offset;

							for (i = 0; i < slot->loopCurrentNestLevel[track]; i++)
							{
								slot->loopSequencePosition[i][track] += offset;
							}
						}
					}
				}
			}

			break;
		}
	}

    end = oldAddress + (newAddress->memSize - sizeof(MemHeader));

    for (i = 0; i < 24; i++)
    {
        voice = &aadMem->synthVoice[i];

        if ((signed char)voice->voiceID >= 0)
        {
            if (((char *)voice->toneAtr >= oldAddress) && ((char *)voice->toneAtr < end))
            {
                voice->toneAtr = (AadToneAtr *)((char *)voice->toneAtr + offset);
            }

            if (((char *)voice->progAtr >= oldAddress) && ((char *)voice->progAtr < end))
            {
                voice->progAtr = (AadProgramAtr *)((char *)voice->progAtr + offset);
            }
        }
    }

	aadMem->flags &= ~0x2;
}

void aadRelocateSfxMemory(void *oldAddress, int offset)
{
    AadDynSfxSnfFileHdr *snfFile;

    snfFile = aadMem->firstDynSfxFile;

    if ((char *)oldAddress == (char *)snfFile)
    {
        snfFile = (AadDynSfxSnfFileHdr *)((char *)snfFile + offset);

        aadMem->firstDynSfxFile = snfFile;
    }

    for (; snfFile != NULL; snfFile = snfFile->nextDynSfxFile)
    {
        if ((char *)oldAddress == (char *)snfFile->prevDynSfxFile)
        {
            snfFile->prevDynSfxFile = (AadDynSfxSnfFileHdr *)((char *)oldAddress + offset);
        }

        if ((char *)oldAddress == (char *)snfFile->nextDynSfxFile)
        {
            snfFile->nextDynSfxFile = (AadDynSfxSnfFileHdr *)((char *)oldAddress + offset);
        }
    }
}

int aadGetNumLoadsQueued()
{
    return aadMem->numLoadReqsQueued;
}

void aadPurgeLoadQueue()
{
    aadMem->nextLoadReqIn = 0;
    aadMem->nextLoadReqOut = 0;

    aadMem->numLoadReqsQueued = 0;
}

void aadProcessLoadQueue()
{
    AadDynamicSfxLoadInfo *info;
    int i;
    char *p;

    info = &aadMem->dynamicSfxLoadInfo;

    if (!(info->flags & 0x1))
    {
        for (i = 0; i < 2; i++)
        {
            if (aadMem->dynamicBankStatus[i] == 1)
            {
                return;
            }
        }

        if (aadMem->numLoadReqsQueued != 0 && aadMem->sramDefragInfo.status == AAD_SRAM_DEFRAG_IDLE && gDefragRequest == 0)
        {
            AadDynamicLoadRequest *loadReq;

            loadReq = &aadMem->loadRequestQueue[aadMem->nextLoadReqOut];

            aadMem->nextLoadReqOut = (aadMem->nextLoadReqOut + 1) & 0xF;

            aadMem->numLoadReqsQueued--;

            switch (loadReq->type)
            {
            case AAD_DYNAMIC_SFX_LOAD_REQ:
            {
                char areaName[12];

                strcpy(areaName, loadReq->fileName);

                p = (char *)strpbrk(areaName, "0123456789");

                if (p != NULL)
                {
                    *p = 0;
                }

                if (loadReq->flags & 0x1)
                {
                    sprintf(info->snfFileName, "\\kain2\\area\\%s\\bin\\%s.snf", areaName, loadReq->fileName);
                    sprintf(info->smfFileName, "\\kain2\\area\\%s\\bin\\%s.smf", areaName, loadReq->fileName);
                }
                else
                {
                    sprintf(info->snfFileName, "\\kain2\\sfx\\object\\%s\\%s.snf", loadReq->fileName, loadReq->fileName);
                    sprintf(info->smfFileName, "\\kain2\\sfx\\object\\%s\\%s.smf", loadReq->fileName, loadReq->fileName);
                }

                gSramFullAlarm = 0;

                info->fileHandle = loadReq->handle;

                info->directoryID = loadReq->directoryID;

                info->loadFlags = loadReq->flags;
                info->flags = 1;

                info->snfFile = NULL;

                info->error = 0;

                info->totalSramUsed = 0;

                if (info->directoryID != 0)
                {
                    LOAD_SetSearchDirectory(info->directoryID);
                }

                aadMem->nonBlockLoadProc(info->snfFileName, aadLoadDynamicSfxReturn, info, 0, &info->snfFile, 47);

                if (info->directoryID != 0)
                {
                    LOAD_SetSearchDirectory(0);
                }

                break;
            }
            case AAD_DYNAMIC_SFX_FREE_REQ:
            {
                int i;
                AadDynSfxSnfFileHdr *snfFile;
                unsigned short *sfxIDListPtr;

                for (snfFile = aadMem->firstDynSfxFile; snfFile != NULL; snfFile = snfFile->nextDynSfxFile)
                {
                    if (snfFile->handle == loadReq->handle)
                    {
                        sfxIDListPtr = (unsigned short *)&snfFile[1];

                        for (i = 0; i < snfFile->numSfxInFile; i++)
                        {
                            aadFreeSingleDynSfx(sfxIDListPtr[i]);
                        }

                        if (snfFile->prevDynSfxFile != NULL)
                        {
                            snfFile->prevDynSfxFile->nextDynSfxFile = snfFile->nextDynSfxFile;
                        }
                        else
                        {
                            aadMem->firstDynSfxFile = snfFile->nextDynSfxFile;
                        }

                        if (snfFile->nextDynSfxFile != NULL)
                        {
                            snfFile->nextDynSfxFile->prevDynSfxFile = snfFile->prevDynSfxFile;
                        }

                        aadMem->memoryFreeProc(snfFile);

                        gSramFullAlarm = 0;
                        break;
                    }
                }

                if (aadCheckSramFragmented())
                {
                    gDefragRequest = 1;
                }

                break;
            }
            case AAD_DYNAMIC_SFX_DUMMY_REQ:
                break;
            }
        }

        if (gDefragRequest != 0 && !SOUND_IsMusicLoading())
        {
            gDefragRequest = 0;

            aadMem->sramDefragInfo.status = AAD_SRAM_DEFRAG_INIT;
        }

        aadProcessSramDefrag();
    }
}

void aadLoadDynamicSfxAbort(AadDynamicSfxLoadInfo *info, int error)
{
    (void)error;

    if (info->snfFile != NULL)
    {
        if (info->flags & 0x2)
        {
            if (info->snfFile->prevDynSfxFile != NULL)
            {
                info->snfFile->prevDynSfxFile->nextDynSfxFile = NULL;
            }
            else
            {
                aadMem->firstDynSfxFile = NULL;
            }
        }

        aadMem->memoryFreeProc(info->snfFile);
    }

    info->flags = 0;
}

void aadLoadDynamicSfxDone(AadDynamicSfxLoadInfo *info)
{
    info->flags = 0;
}

void aadLoadDynamicSfxReturn(void *loadedDataPtr, void *data, void *data2)
{
    AadDynSfxSnfFileHdr *p;
    AadDynamicSfxLoadInfo *info;

    (void)data2;

    info = (AadDynamicSfxLoadInfo *)data;

    if ((info->snfFile == NULL) || (info->snfFile != loadedDataPtr))
    {
        aadLoadDynamicSfxAbort(info, 4110);
    }
    else if ((info->snfFile->snfID != aadCreateFourCharID('a', 'S', 'N', 'F')) || (info->snfFile->snfVersion != 256))
    {
        aadLoadDynamicSfxAbort(info, 4107);
    }
    else
    {
        info->snfFile->handle = info->fileHandle;

        p = aadMem->firstDynSfxFile;

        if (p != NULL)
        {
            for (; p->nextDynSfxFile != NULL; p = p->nextDynSfxFile);

            p->nextDynSfxFile = info->snfFile;

            info->snfFile->prevDynSfxFile = p;
        }
        else
        {
            aadMem->firstDynSfxFile = info->snfFile;

            info->snfFile->prevDynSfxFile = NULL;
        }

        info->snfFile->nextDynSfxFile = NULL;

        info->smfLoadingState = AAD_SMF_LOADSTATE_INIT;

        info->flags |= 0x2;

        if (info->directoryID != 0)
        {
            LOAD_SetSearchDirectory(info->directoryID);
        }

        aadMem->nonBlockBufferedLoadProc(info->smfFileName, (void *)aadLoadDynamicSfxReturn2, info, NULL);

        if (info->directoryID != 0)
        {
            LOAD_SetSearchDirectory(0);
        }
    }
}

int aadWaveMalloc(unsigned short waveID, unsigned long waveSize)
{
	AadNewSramBlockDesc *sramDesc;
    AadNewSramBlockDesc *bestFit; 
    AadNewSramBlockDesc *next; 
    AadNewSramBlockDesc *sramDescTbl; 
    unsigned long safeWaveSize; 
    int i; 
    int sramDescIndex; 
    int bestFitIndex; 

	waveSize >>= 3;
    
	safeWaveSize = waveSize & ~(0x1 | 0x2 | 0x4); 

	if ((bestFitIndex = waveSize) & 0x7) // this line is devious 
	{
		safeWaveSize += 8;
	}

	bestFit      = NULL;
	bestFitIndex = 255;
    
	sramDescIndex = aadMem->firstSramBlockDescIndex;
	sramDescTbl   = aadMem->sramDescriptorTbl;
    
	sramDesc = &sramDescTbl[sramDescIndex];

	for (i = 128; sramDesc != NULL; )
	{
		if (i-- == 0)
		{
			break;
		}

		if ((!(sramDesc->waveID & 0x4000) && (sramDesc->size >= safeWaveSize)) && ((bestFit == NULL) || (sramDesc->size < bestFit->size)))
		{
            bestFitIndex = sramDescIndex;
            bestFit      = sramDesc;
		}

        if (((signed char)sramDesc->nextIndex >= 0) && (sramDesc->nextIndex != sramDescIndex))
        {
            sramDescIndex = sramDesc->nextIndex;
        
            sramDesc = &sramDescTbl[sramDescIndex];
        }
        else
        {
            sramDesc = NULL;
        }
	}

	if (bestFit != NULL)
	{
		bestFit->waveID = waveID | 0xC000;

		if (waveSize < bestFit->size)
		{
			if ((signed char)bestFit->nextIndex >= 0)
			{
				next = &sramDescTbl[bestFit->nextIndex];

				if (!(next->waveID & 0x4000))
				{
					next->address -= bestFit->size - waveSize;
                    next->size    += bestFit->size - waveSize;

					bestFit->size = waveSize;

					return bestFitIndex;
				}
			}

			sramDescIndex = aadMem->nextSramDescIndex;

			sramDesc = &sramDescTbl[sramDescIndex];

            i = sramDescIndex;

            if (sramDesc->waveID & 0x8000)
            {
                int temp; // not from decls.h

                temp = sramDescIndex;

                for (; sramDesc->waveID & 0x8000; sramDesc = &sramDescTbl[i])
                {
                    i = (i + 1) & 0x7F;
    
                    if (i == temp)
                    {
                        return 255;
                    }
                    else
                    {
                        sramDescIndex = i;
                    }
                }
            }

			aadMem->nextSramDescIndex = (aadMem->nextSramDescIndex + 8) & 0x7F;

			sramDesc->waveID = 32768;
			
            sramDesc->address = bestFit->address + waveSize;
            sramDesc->size    = bestFit->size    - waveSize;
			
            sramDesc->prevIndex = bestFitIndex;
			sramDesc->nextIndex = bestFit->nextIndex;

			if ((signed char)sramDesc->nextIndex >= 0)
			{
				sramDescTbl[sramDesc->nextIndex].prevIndex = sramDescIndex;
			}

			bestFit->size = waveSize;
            
			bestFit->nextIndex = sramDescIndex;
		}
        
		return bestFitIndex;
	}

	return 255;
}

unsigned long aadGetSramBlockAddr(int handle)
{
    AadNewSramBlockDesc *sramDesc;

    if (handle < 128)
    {
        sramDesc = &aadMem->sramDescriptorTbl[handle];

        return sramDesc->address << 3;
    }

    return 0;
}

void aadWaveFree(int handle)
{
    AadNewSramBlockDesc *sramDesc;
    AadNewSramBlockDesc *sramDescTbl;

    if (handle < 128)
    {
        AadNewSramBlockDesc *next;
        AadNewSramBlockDesc *prev;

        sramDescTbl = &aadMem->sramDescriptorTbl[0];

        sramDesc = &sramDescTbl[handle];

        sramDesc->waveID = 0x8000;

        if ((signed char)sramDesc->nextIndex >= 0)
        {
            next = &sramDescTbl[sramDesc->nextIndex];

            if (!(next->waveID & 0x4000))
            {
                sramDesc->size += next->size;

                next->waveID = 0;

                sramDesc->nextIndex = next->nextIndex;

                if (((signed char)sramDesc->nextIndex << 24) >= 0)
                {
                    sramDescTbl[sramDesc->nextIndex].prevIndex = handle;
                }
            }
        }

        if ((signed char)sramDesc->prevIndex >= 0)
        {
            prev = &sramDescTbl[sramDesc->prevIndex];

            if (!(prev->waveID & 0x4000))
            {
                prev->size += sramDesc->size;

                sramDesc->waveID = 0;

                prev->nextIndex = sramDesc->nextIndex;

                if (((signed char)prev->nextIndex << 24) >= 0)
                {
                    sramDescTbl[sramDesc->nextIndex].prevIndex = sramDesc->prevIndex;
                }
            }
        }
    }
}

void aadFreeSingleDynSfx(int sfxID)
{
    int ti;
    int wi;
    AadLoadedSfxToneAttr *toneAttr;
    AadLoadedSfxWaveAttr *waveAttr;

    ti = aadMem->sfxToneMasterList[sfxID];

    if (ti < 254)
    {
        toneAttr = &aadMem->sfxToneAttrTbl[ti];

        if (--toneAttr->referenceCount == 0)
        {
            aadMem->sfxToneMasterList[sfxID] = 255;

            wi = aadMem->sfxWaveMasterList[toneAttr->waveID];

            if (wi < 254)
            {
                waveAttr = &aadMem->sfxWaveAttrTbl[wi];

                if (--waveAttr->referenceCount == 0)
                {
                    aadMem->sfxWaveMasterList[toneAttr->waveID] = 255;

                    aadWaveFree(waveAttr->sramHandle);
                }
            }
        }
    }
}

void setSramFullAlarm()
{ 
	AadNewSramBlockDesc *sramDescTbl; 
    AadNewSramBlockDesc *sramDesc;  
    long totalUsed;                      
    long totalFree;                         
    long largestFree;                     
    long numFreeBlocks;                      
    long numUsedBlocks;                     
    int i;                                   

	totalUsed = 0;
	totalFree = 0;
    
	largestFree = 0;
    
	numFreeBlocks = 0;
	numUsedBlocks = 0;

	sramDescTbl = aadMem->sramDescriptorTbl;

	sramDesc = sramDescTbl + aadMem->firstSramBlockDescIndex;

	i = 128;
    
	while (sramDesc != NULL)
	{
		if (sramDesc->waveID & 0x4000)
		{
			numUsedBlocks++;
			totalUsed += sramDesc->size;
		}
		else
		{
			numFreeBlocks++;
			totalFree += sramDesc->size;
			
			if (largestFree < sramDesc->size)
			{
				largestFree = sramDesc->size;
			}
		}

		if ((signed char)sramDesc->nextIndex >= 0)
		{
			sramDesc = sramDescTbl + sramDesc->nextIndex;
		}
		else
		{
			sramDesc = NULL;
		}

		if (--i == 0) 
        {
			break;
        }
	}

	gSramFullAlarm = 1;

	gSramUsedBlocks = numUsedBlocks;

	gSramTotalUsed = totalUsed << 3;
	gSramTotalFree = totalFree << 3;

	gSramLargestFree = largestFree << 3;

	gSramFreeBlocks = numFreeBlocks;
}

void aadLoadSingleDynSfx(AadDynamicSfxLoadInfo *info)
{
    int i;
    AadLoadedSfxToneAttr *toneAttr;
    AadLoadedSfxWaveAttr *waveAttr;
    AadDynSfxAttr *attr;

    attr = &info->attr;

    info->waveTransferAddr = 0;

    if (aadMem->sfxToneMasterList[info->attr.sfxID] == 254)
    {
        aadMem->sfxToneMasterList[info->attr.sfxID] = 255;
    }

    i = aadMem->sfxToneMasterList[info->attr.sfxID];

    if (i != 255)
    {
        toneAttr = &aadMem->sfxToneAttrTbl[i];

        toneAttr->referenceCount++;

        info->smfLoadingState = 2;
        return;
    }

    i = aadMem->nextToneIndex;

    toneAttr = &aadMem->sfxToneAttrTbl[i];

    while (toneAttr->referenceCount != 0)
    {
        i = (i + 1) & 0x7F;

        if (i == aadMem->nextToneIndex)
        {
            info->smfLoadingState = 2;

            aadMem->sfxToneMasterList[attr->sfxID] = 254;

            setSramFullAlarm();
            return;
        }

        toneAttr = &aadMem->sfxToneAttrTbl[i];
    }

    aadMem->nextToneIndex = (aadMem->nextToneIndex + 8) & 0x7F;

    toneAttr->referenceCount = 1;
    
    toneAttr->waveID = attr->waveID;

    toneAttr->toneAttr = attr->toneAttr;

    aadMem->sfxToneMasterList[attr->sfxID] = i;

    i = aadMem->sfxWaveMasterList[attr->waveID];

    if (i != 255)
    {
        waveAttr = &aadMem->sfxWaveAttrTbl[i];

        waveAttr->referenceCount++;

        info->smfLoadingState = 2;
        return;
    }

    i = aadMem->nextWaveIndex;

    while ((waveAttr = &aadMem->sfxWaveAttrTbl[i])->referenceCount != 0)
    {
        if (++i >= 120)
        {
            i = 0;
        }

        if (i == aadMem->nextWaveIndex)
        {
            aadFreeSingleDynSfx(attr->sfxID);

            info->smfLoadingState = 2;

            aadMem->sfxToneMasterList[attr->sfxID] = 254;

            setSramFullAlarm();
            return;
        }
    }

    aadMem->nextWaveIndex += 8;

    if (aadMem->nextWaveIndex >= 120)
    {
        aadMem->nextWaveIndex -= 120;
    }

    waveAttr->referenceCount = 1;

    aadMem->sfxWaveMasterList[attr->waveID] = i;

    waveAttr->sramHandle = aadWaveMalloc(attr->waveID, attr->waveSize);

    if (waveAttr->sramHandle < 128)
    {
        info->waveTransferAddr = aadGetSramBlockAddr(waveAttr->sramHandle);

        info->smfLoadingState = 3;
        return;
    }

    aadFreeSingleDynSfx(attr->sfxID);

    info->smfLoadingState = 2;

    aadMem->sfxToneMasterList[attr->sfxID] = 254;

    setSramFullAlarm();
}

void HackCallback()
{
    SpuSetTransferCallback(NULL);

    aadLoadDynamicSfxReturn2(smfDataPtr, smfBytesLeft, 0, smfInfo, NULL);
}

void aadLoadDynamicSfxReturn2(void *loadedDataPtr, long loadedDataSize, short status, void *data1, void *data2)
{
    unsigned char *dataPtr;
    unsigned long dataOffset;
    unsigned long bytesRemaining;
    AadDynamicSfxLoadInfo *info;
    unsigned long n;

    (void)status;
    (void)data2;

    info = (AadDynamicSfxLoadInfo *)data1;

    dataOffset = 0;

    bytesRemaining = loadedDataSize;

    dataPtr = (unsigned char *)loadedDataPtr;

    while (bytesRemaining != 0)
    {
        switch (info->smfLoadingState)
        {
        case AAD_SMF_LOADSTATE_INIT:
            if (((AadDynSfxSnfFileHdr *)dataPtr)->snfID != aadCreateFourCharID('a', 'S', 'M', 'F'))
            {
                aadLoadDynamicSfxAbort(info, 4107);
                return;
            }
            else if (((AadDynSfxSnfFileHdr *)dataPtr)->snfVersion != 256)
            {
                aadLoadDynamicSfxAbort(info, 4108);
                return;
            }
            else
            {
                if ((((AadDynSfxSnfFileHdr *)dataPtr)->uniqueID != info->snfFile->uniqueID) || (((AadDynSfxSnfFileHdr *)dataPtr)->handle != info->snfFile->numSfxInFile))
                {
                    aadLoadDynamicSfxAbort(info, 4109);
                    return;
                }
                else
                {
                    dataOffset += 16;

                    bytesRemaining -= 16;

                    info->numSfxToLoad = info->snfFile->numSfxInFile;

                    info->smfLoadingState = AAD_SMF_LOADSTATE_ATTRIBUTES;

                    info->bytesToLoad = 24;
                }
            }

            break;
        case AAD_SMF_LOADSTATE_ATTRIBUTES:
            n = info->bytesToLoad;

            if (bytesRemaining < n)
            {
                n = bytesRemaining;
            }

            memcpy((char *)info - (info->bytesToLoad - 148), &dataPtr[dataOffset], n);

            dataOffset += n;

            bytesRemaining -= n;

            info->bytesToLoad -= n;

            if (info->bytesToLoad == 0)
            {
                aadLoadSingleDynSfx(info);

                info->bytesToLoad = info->attr.waveSize;
            }

            break;
        case AAD_SMF_LOADSTATE_SKIP_WAVEDATA:
            n = info->bytesToLoad;

            if (bytesRemaining < n)
            {
                n = bytesRemaining;
            }

            dataOffset += n;

            bytesRemaining -= n;

            info->bytesToLoad -= n;

            if (info->bytesToLoad == 0)
            {
                if (--info->numSfxToLoad != 0)
                {
                    info->smfLoadingState = AAD_SMF_LOADSTATE_ATTRIBUTES;

                    info->bytesToLoad = 24;
                }
                else
                {
                    aadLoadDynamicSfxDone(info);
                    return;
                }
            }

            break;
        case AAD_SMF_LOADSTATE_LOAD_WAVEDATA:
            n = info->bytesToLoad;

            if (bytesRemaining < n)
            {
                n = bytesRemaining;
            }

            bytesRemaining -= n;

            aadWaitForSramTransferComplete();

            SpuSetTransferCallback(HackCallback);
            SpuSetTransferStartAddr(info->waveTransferAddr);

            SpuWrite(&dataPtr[dataOffset], n);

            dataOffset += n;

            info->waveTransferAddr += n;

            info->bytesToLoad -= n;

            if (info->bytesToLoad == 0)
            {
                info->totalSramUsed += info->attr.waveSize;

                if (--info->numSfxToLoad == 0)
                {
                    SpuSetTransferCallback(NULL);

                    aadLoadDynamicSfxDone(info);
                    return;
                }
                else
                {
                    info->smfLoadingState = AAD_SMF_LOADSTATE_ATTRIBUTES;

                    info->bytesToLoad = 24;

                    if (bytesRemaining == 0)
                    {
                        SpuSetTransferCallback(NULL);
                    }
                    else
                    {
                        smfDataPtr = &dataPtr[dataOffset];

                        smfBytesLeft = bytesRemaining;

                        smfInfo = info;
                        return;
                    }
                }
            }
            else if (bytesRemaining != 0)
            {
                smfDataPtr = &dataPtr[dataOffset];

                smfBytesLeft = bytesRemaining;

                smfInfo = info;
                return;
            }
            else
            {
                SpuSetTransferCallback(NULL);
            }

            break;
        }
    }
}

int aadCheckSramFragmented()
{

    AadNewSramBlockDesc *sramDescTbl;
    AadNewSramBlockDesc *sramDesc;
    long totalFree;
    long smallestFree;
    long numFreeBlocks;
    int i;
    int defragNeeded;

    totalFree = 0;
    smallestFree = 999999;
    numFreeBlocks = 0;

    sramDescTbl = aadMem->sramDescriptorTbl;
    sramDesc = &sramDescTbl[aadMem->firstSramBlockDescIndex];

    i = 128;

    while (sramDesc != NULL)
    {
        if (!(sramDesc->waveID & 0x4000))
        {
            numFreeBlocks++;

            totalFree += sramDesc->size;

            if (sramDesc->size < smallestFree)
            {
                smallestFree = sramDesc->size;
            }
        }

        if ((signed char)sramDesc->nextIndex >= 0)
        {
            sramDesc = &sramDescTbl[sramDesc->nextIndex];
        }
        else
        {
            sramDesc = NULL;
        }

        if (--i == 0)
        {
            break;
        }
    }

    defragNeeded = 0;

    if (numFreeBlocks >= 3)
    {
        defragNeeded = smallestFree < (totalFree >> 2);
    }

    return defragNeeded;
}

void aadProcessSramDefrag()
{
    AadSramDefragInfo *info;
    AadNewSramBlockDesc *sramDescTbl;
    AadNewSramBlockDesc *firstBlock;
    AadNewSramBlockDesc *secondBlock;
    int n;
    int waveID;
    int firstBlockIndex;
    int secondBlockIndex;

    info = &aadMem->sramDefragInfo;

    switch (aadMem->sramDefragInfo.status)
    {
    case AAD_SRAM_DEFRAG_IDLE:
        break;
    case AAD_SRAM_DEFRAG_INIT:

        firstBlockIndex = aadMem->firstSramBlockDescIndex;
        sramDescTbl = aadMem->sramDescriptorTbl;
        firstBlock = &sramDescTbl[firstBlockIndex];

        n = 128;

        while (firstBlock != NULL)
        {
            if (!(firstBlock->waveID & 0x4000))
            {
                break;
            }

            n--;

            firstBlockIndex = firstBlock->nextIndex;

            if (n != 0 && firstBlockIndex < 128)
            {
                firstBlock = &sramDescTbl[firstBlockIndex];
            }
            else
            {
                firstBlock = NULL;
            }
        }

        if (firstBlock == NULL)
        {
            info->status = AAD_SRAM_DEFRAG_IDLE;
            break;
        }

        if (firstBlock->nextIndex >= 128)
        {
            info->status = AAD_SRAM_DEFRAG_IDLE;
            break;
        }

        secondBlockIndex = firstBlock->nextIndex;
        secondBlock = &sramDescTbl[secondBlockIndex];

        if (!(secondBlock->waveID & 0x4000))
        {
            goto label;
        }

        info->fragBuffer = aadMem->memoryMallocProc(4096, 48);

        if (info->fragBuffer == NULL)
        {
            info->status = AAD_SRAM_DEFRAG_IDLE;
            break;
        }

        waveID = secondBlock->waveID & 0x3FFF;

        info->masterListEntry = aadMem->sfxWaveMasterList[waveID];

        if (info->masterListEntry >= 254)
        {
            aadMem->memoryFreeProc(info->fragBuffer);
        label:
            info->status = AAD_SRAM_DEFRAG_IDLE;
            break;
        }

        aadMem->sfxWaveMasterList[waveID] = 255;

        for (n = 0; n < 24; n++)
        {
            AadSynthVoice *voice;

            voice = &aadMem->synthVoice[n];

            if ((voice->voiceID == 208) && ((aadMem->voiceStatus[n] != 0) && (aadMem->voiceStatus[n] != 2)) && (((unsigned short *)voice->toneAtr)[-1] == waveID))
            {
                aadStopSfx(voice->handle);
            }
        }

        info->waveID = waveID;

        info->destSramAddr = firstBlock->address << 3;
        info->srcSramAddr = secondBlock->address << 3;

        info->moveSize = secondBlock->size * 8;

        n = firstBlock->size;

        firstBlock->size = secondBlock->size;
        secondBlock->size = n;

        n = firstBlock->waveID;

        firstBlock->waveID = secondBlock->waveID;
        secondBlock->waveID = n;

        secondBlock->address = firstBlock->address + firstBlock->size;

        if ((signed char)secondBlock->nextIndex >= 0)
        {
            AadNewSramBlockDesc *next;

            next = &sramDescTbl[secondBlock->nextIndex];

            if (!(next->waveID & 0x4000))
            {
                secondBlock->size += next->size;
                next->waveID = 0;
                secondBlock->nextIndex = next->nextIndex;

                if (secondBlock->nextIndex < 128)
                {
                    sramDescTbl[secondBlock->nextIndex].prevIndex = secondBlockIndex;
                }
            }
        }

        aadMem->sfxWaveAttrTbl[info->masterListEntry].sramHandle = firstBlockIndex;
        info->status = AAD_SRAM_DEFRAG_READ_BLOCK;
        break;

    case AAD_SRAM_DEFRAG_READ_BLOCK:
        if (SpuIsTransferCompleted(0))
        {
            if (info->moveSize <= 4096)
            {
                n = info->moveSize;
            }
            else
            {
                n = 4096;
            }

            SpuSetTransferStartAddr(info->srcSramAddr);
            SpuRead(info->fragBuffer, n);

            info->readSize = n;
            info->status = AAD_SRAM_DEFRAG_WRITE_BLOCK;
        }

        break;
    case AAD_SRAM_DEFRAG_WRITE_BLOCK:
        if (SpuIsTransferCompleted(0))
        {
            SpuSetTransferStartAddr(info->destSramAddr);

            n = info->readSize;

            SpuWrite(info->fragBuffer, n);

            info->srcSramAddr += n;
            info->moveSize -= n;
            info->destSramAddr += n;

            if (info->moveSize != 0)
            {
                info->status = AAD_SRAM_DEFRAG_READ_BLOCK;
                break;
            }

            aadMem->memoryFreeProc(info->fragBuffer);
            aadMem->sfxWaveMasterList[info->waveID] = info->masterListEntry;

            if (aadCheckSramFragmented())
            {
                info->status = AAD_SRAM_DEFRAG_INIT;
            }
            else
            {
                info->status = AAD_SRAM_DEFRAG_IDLE;
            }
        }

        break;
    }
}

int aadIsSfxLoaded(unsigned int toneID)
{
    toneID = aadMem->sfxToneMasterList[toneID];

    if (toneID < 254)
    {
        return 1;
    }
    else if (toneID == 254)
    {
        return -1;
    }

    return 0;
}

void aadInitSequenceSlot(AadSequenceSlot *slot)
{
    AadSequenceHdr *seqHdr;
    // unsigned long trackOffset; // unused
    int i;
    int bank;

    bank = slot->sequenceAssignedDynamicBank;

    slot->slotFlags &= 0x1;

    slot->status = 0;

    slot->selectedDynamicBank = bank;

    seqHdr = (AadSequenceHdr *)aadMem->dynamicSequenceAddressTbl[bank][slot->sequenceNumberAssigned];

    for (i = 0; i < 16; i++)
    {
        if (i < seqHdr->numTracks)
        {
            slot->sequencePosition[i] = (unsigned char *)seqHdr + ((int *)seqHdr)[i + 4];
        }
        else
        {
            slot->sequencePosition[i] = NULL;
        }

        slot->trackFlags[i] = 0;

        slot->loopCurrentNestLevel[i] = 0;

        slot->eventsInQueue[i] = 0;

        slot->eventIn[i] = 0;
        slot->eventOut[i] = 0;

        slot->trackFlags[i] |= 0x20;
    }

    for (i = 0; i < 16; i++)
    {
        slot->currentDynamicBank[i] = slot->sequenceAssignedDynamicBank;
        slot->currentProgram[i] = 255;

        slot->volume[i] = MAX_RAW_VOLUME;

        slot->panPosition[i] = 63;

        slot->pitchWheel[i] = 8192;
    }

    slot->selectedSlotPtr = slot;

    slot->delayedMuteMode = 0;
    slot->delayedMuteCmds = 0;
    slot->delayedUnMuteCmds = 0;

    slot->selectedSlotNum = slot->thisSlotNumber;
}

int aadWaitForSramTransferComplete()
{
    int n;

    for (n = 100000; n != 0; )
    {
        if (SpuIsTransferCompleted(0) != 0)
        {
            return 1;
        }

        n--;
    }

    return 0;
}

void aadInitReverb()
{
    SpuSetReverbModeType(aadGetReverbMode());
    SpuSetReverbVoice(0, 0xFFFFFF);

    if (aadWaitForSramTransferComplete() != 0)
    {
        SpuClearReverbWorkArea(aadGetReverbMode());
    }

    SpuSetReverbModeDepth(aadGetReverbDepth(), aadGetReverbDepth());
    SpuSetReverb(1);
}

void aadShutdownReverb()
{
    if (aadWaitForSramTransferComplete() != 0)
    {
        SpuClearReverbWorkArea(aadGetReverbMode());
    }
}

int aadGetReverbMode()
{
    return 3;
}

static unsigned long aadReverbModeSize[10] = {0x00000000, 0x000026C0, 0x00001F40, 0x00004840, 0x00006FE0, 0x00000ADE0, 0x0000F6C0, 0x00018040, 0x00018040, 0x00003C00};

unsigned long aadGetReverbSize()
{
    return aadReverbModeSize[aadGetReverbMode()] + 64;
}

int aadGetReverbDepth()
{
    return 10000;
}

int aadGetNumDynamicSequences(int bank)
{
    if (aadMem->dynamicBankStatus[bank] == 2)
    {
        return aadMem->dynamicSoundBankHdr[bank]->numSequences;
    }

    return 0;
}

int aadAssignDynamicSequence(int bank, int sequenceNumber, int slotNumber)
{
    AadTempo tempo;
    AadSequenceSlot *slot;
    int i;

    if (aadMem->dynamicBankStatus[bank] != 2)
    {
        return 0x1007;
    }

    slot = aadMem->sequenceSlots[slotNumber];

    slot->sequenceNumberAssigned = sequenceNumber;

    slot->sequenceAssignedDynamicBank = bank;

    aadInitSequenceSlot(slot);

    aadAllNotesOff(slotNumber);

    if (slot->tempo.ticksPerUpdate == 0)
    {
        aadSetSlotTempo(slotNumber, aadGetTempoFromDynamicSequence(bank, sequenceNumber, &tempo));
    }

    slot->channelMute = 0;

    slot->enableSustainUpdate = 0;

    slot->ignoreTranspose = 0;

    for (i = 0; i < 16; i++)
    {
        slot->transpose[i] = 0;
    }

    return 0;
}

AadTempo *aadGetTempoFromDynamicSequence(int bank, int sequenceNumber, AadTempo *tempo)
{
    AadSequenceHdr *seqHdr;

    if (aadMem->dynamicBankStatus[bank] == 2)
    {
        seqHdr = (AadSequenceHdr *)aadMem->dynamicSequenceAddressTbl[bank][sequenceNumber];

        tempo->quarterNoteTime = seqHdr->quarterNoteTime;

        tempo->ppqn = seqHdr->ppqn;
    }

    return tempo;
}

void aadSetSlotTempo(int slotNumber, AadTempo *tempo)
{
    AadSequenceSlot *slot;
    unsigned long tickTime;
    // unsigned long tickTimeRemainder; // unused

    slot = aadMem->sequenceSlots[slotNumber];

    tickTime = ((tempo->quarterNoteTime / tempo->ppqn) << 16) + (((tempo->quarterNoteTime % tempo->ppqn) << 16) / tempo->ppqn);

    slot->tempo.tickTimeFixed = tickTime;

    slot->tempo.ticksPerUpdate = aadUpdateRate[aadMem->updateMode & 0x3] / tickTime;
    slot->tempo.errorPerUpdate = aadUpdateRate[aadMem->updateMode & 0x3] % slot->tempo.tickTimeFixed;

    slot->tempo.quarterNoteTime = tempo->quarterNoteTime;

    slot->tempo.ppqn = tempo->ppqn;
}

void aadStartSlot(int slotNumber)
{
    AadSequenceSlot *slot;

    if (slotNumber < aadMem->numSlots)
    {
        slot = aadMem->sequenceSlots[slotNumber];

        if ((!(slot->status & 0x1)) && (slot->sequenceNumberAssigned != 255))
        {
            aadInitSequenceSlot(slot);

            slot->status |= 0x1;
        }
    }
}

void aadStopSlot(int slotNumber)
{
    AadSequenceSlot *slot;

    if (slotNumber < aadMem->numSlots)
    {
        slot = aadMem->sequenceSlots[slotNumber];

        if (slot->sequenceNumberAssigned != 255)
        {
            slot->status &= ~0x1;

            aadInitSequenceSlot(slot);

            aadAllNotesOff(slotNumber);
        }
    }
}

void aadStopAllSlots()
{
    AadSequenceSlot *slot;
    int slotNumber;

    for (slotNumber = 0; slotNumber < aadMem->numSlots; slotNumber++)
    {
        slot = aadMem->sequenceSlots[slotNumber];

        if ((slot->status & 0x1))
        {
            aadStopSlot(slotNumber);
        }

        slot->sequenceNumberAssigned = 255;
    }
}

void aadDisableSlot(int slotNumber)
{
    if (slotNumber < aadMem->numSlots)
    {
        aadMem->sequenceSlots[slotNumber]->slotFlags |= 0x1;

        aadAllNotesOff(slotNumber);
    }
}

void aadEnableSlot(int slotNumber)
{
    if (slotNumber < aadMem->numSlots)
    {
        aadMem->sequenceSlots[slotNumber]->slotFlags &= ~0x1;
    }
}

void aadPauseSlot(int slotNumber)
{
    if (slotNumber < aadMem->numSlots)
    {
        aadMem->sequenceSlots[slotNumber]->status &= ~0x1;

        aadAllNotesOff(slotNumber);
    }
}

void aadResumeSlot(int slotNumber)
{
    AadSequenceSlot *slot;
    int track;

    if (slotNumber < aadMem->numSlots)
    {
        slot = aadMem->sequenceSlots[slotNumber];

        if (slot->sequenceNumberAssigned != 255)
        {
            for (track = 0; track < 16; track++)
            {
                slot->trackFlags[track] |= 0x20;
            }

            slot->status |= 0x1;
        }
    }
}

int aadGetSlotStatus(int slotNumber)
{
    return aadMem->sequenceSlots[slotNumber]->status;
}

void aadAllNotesOff(int slotNumber)
{
    AadSynthVoice *voice;
    unsigned long vmask;
    int i;
    AadSequenceSlot *slot;

    vmask = 0;

    slot = aadMem->sequenceSlots[slotNumber];

    for (i = 0; i < 24; i++)
    {
        voice = &aadMem->synthVoice[i];

        if ((voice->voiceID & 0xF0) == slot->slotID)
        {
            voice->voiceID = 255;

            vmask |= voice->voiceMask;

            voice->flags |= 0x2;
        }
    }

    if (vmask != 0)
    {
        aadMem->voiceKeyOffRequest |= vmask;
        aadMem->voiceKeyOnRequest &= ~vmask;
    }
}

void aadMuteChannels(AadSequenceSlot *slot, unsigned long channelList)
{
    AadSynthVoice *voice;
    unsigned long vmask;
    unsigned long delayedMute;
    int channel;
    int i;

    delayedMute = slot->delayedMuteMode & channelList;

    if (delayedMute != 0)
    {
        slot->delayedMuteCmds |= delayedMute;
        channelList &= ~delayedMute;
    }

    vmask = 0;

    slot->channelMute |= channelList;

    for (channel = 0; channel < 16; channel++)
    {
        if ((channelList & (1 << channel)))
        {
            for (i = 0; i < 24; i++)
            {
                voice = &aadMem->synthVoice[i];

                if (voice->voiceID == (slot->slotID | channel))
                {
                    voice->voiceID = 255;
                    vmask |= voice->voiceMask;
                }
            }
        }
    }

    if (vmask != 0)
    {
        aadMem->voiceKeyOffRequest |= vmask;
        aadMem->voiceKeyOnRequest &= ~vmask;
    }
}

void aadUnMuteChannels(AadSequenceSlot *slot, unsigned long channelList)
{
    unsigned long delayedUnMute;

    delayedUnMute = slot->delayedMuteMode & channelList;

    if (delayedUnMute != 0)
    {
        slot->delayedUnMuteCmds |= delayedUnMute;

        channelList &= ~delayedUnMute;
    }

    slot->channelMute &= ~channelList;
}

void (*aadInstallEndSequenceCallback(void (*callbackProc)(), long data))()
{
    void (*previousCallbackProc)();

    previousCallbackProc = (void *)aadMem->endSequenceCallback;

    aadMem->endSequenceCallback = callbackProc;
    aadMem->endSequenceCallbackData = data;

    return previousCallbackProc;
}

void aadSetUserVariable(int variableNumber, int value)
{
    aadMem->userVariables[variableNumber] = value;
}

void aadSetNoUpdateMode(int noUpdate)
{
    if (noUpdate != 0)
    {
        aadMem->flags |= 0x2;
    }
    else
    {
        aadMem->flags &= ~0x2;
    }
}

void aadPauseSound()
{
    int i;

    if (!(aadMem->flags & 0x8))
    {
        aadMem->flags |= 0xC;

        for (i = 0; i < 24; i++)
        {
            aadMem->synthVoice[i].flags &= ~0x2;

            SpuGetVoicePitch(i, &aadMem->voicePitchSave[i]);

            SpuSetVoicePitch(i, 0);
        }
    }
}

void aadCancelPauseSound()
{
    aadMem->flags &= ~0xC;
}

void aadResumeSound()
{
    int i;

    if ((aadMem->flags & 0x8))
    {
        aadMem->flags &= ~0xC;

        for (i = 0; i < 24; i++)
        {
            if (!(aadMem->synthVoice[i].flags & 0x2))
            {
                SpuSetVoicePitch(i, aadMem->voicePitchSave[i]);
            }
        }
    }
}
