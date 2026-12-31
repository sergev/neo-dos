// SPDX-License-Identifier: GPL-2.0-or-later
// Native DOS continuations. Frames describe values, never addresses of a
// host stack or code. A freshly started machine recreates the same call
// chain; the provider restores its locals before the loaded CPU runs on.
#pragma once
#include "dbp_serialize.h"
#include <cassert>
#include <cstring>
#include <functional>
#include <vector>

struct NeoResumeFrame
{
    unsigned tag;
    std::function<void(DBPArchive&, bool)> fields;
    NeoResumeFrame(unsigned tag_, std::function<void(DBPArchive&, bool)> fields_);
    ~NeoResumeFrame();
    NeoResumeFrame(const NeoResumeFrame&) = delete;
    NeoResumeFrame& operator=(const NeoResumeFrame&) = delete;
};
bool NeoResumeSafe();

// Forced shutdown ends native guest calls too. Returning from an unfinished
// page fault would let its caller use a page the guest never made present.
struct NeoDosShutdown {};
template<class Number> struct NeoScopeCount
{
    Number &count;
    explicit NeoScopeCount(Number &value) : count(value) { ++count; }
    ~NeoScopeCount() { --count; }
    NeoScopeCount(const NeoScopeCount&) = delete;
    NeoScopeCount& operator=(const NeoScopeCount&) = delete;
};
using NeoNestedRun = NeoScopeCount<int>;
void PAGING_NEODOS_Shutdown();
void DOSBOX_NEODOS_Shutdown();
