#pragma once
#include <M5Unified.h>
#include "clawd_story_policy.h"
#include "clawd_play.h"

void clawdPlayDraw(LGFX_Sprite& canvas,ClawdPlay::Move move,uint32_t elapsedMs);

void clawdRestDraw(LGFX_Sprite& canvas,float fraction);
void clawdReactionDraw(LGFX_Sprite& canvas,bool search,uint32_t elapsedMs);

// Draw only the existing 135x110 character area at y=60. No heap buffers.
void clawdStoryDraw(LGFX_Sprite& canvas,ClawdStory::Id id,uint32_t elapsedMs,uint32_t seed=0);
