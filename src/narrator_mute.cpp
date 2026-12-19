// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "narrator_mute.h"

#include <algorithm>
#include <array>

#include <rex/cvar.h>
#include <rex/logging.h>

#include "ui/gameplay_page.h"

REXCVAR_DEFINE_BOOL(fm4_mute_narrator, false, "Forza Motorsport 4",
                    "Silences the World Tour narrator from the next line; Autovista commentary stays")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

namespace fm4_static_recomp {
namespace {

// The VO_* play IDs in ui4audio.xml, hashed by the game's case-insensitive rotate-7/XOR hash.
// IDs do not depend on the language bank; no FMOD allocation is inspected or changed.
constexpr std::array<uint32_t, 142> kNarratorEvents = {
    0x0117BADB, 0x052F956B, 0x052F95EB, 0x052F966B, 0x052F96EB, 0x052F976B,
    0x0666E8E4, 0x092ADA68, 0x0A896F1E, 0x0D92CB21, 0x0DB19D12, 0x1349E07E,
    0x16CA3128, 0x16CA32A8, 0x16CA7228, 0x16CA73A8, 0x16CA7728, 0x16CA77A8,
    0x16CAB028, 0x16CAB0A8, 0x16CAB128, 0x16CAB1A8, 0x16CAB228, 0x16CAB328,
    0x16CAB3A8, 0x16CAB728, 0x16CAB7A8, 0x16CAF028, 0x16CAF0A8, 0x16CAF1A8,
    0x16CAF228, 0x16CAF328, 0x16CAF728, 0x16CAF7A8, 0x16CBF028, 0x16CBF0A8,
    0x16CBF1A8, 0x16CBF728, 0x16CBF7A8, 0x1B373BED, 0x1D768E55, 0x205351BA,
    0x215351BA, 0x2599EAA0, 0x267EE25B, 0x285351BA, 0x295351BA, 0x2A5351BA,
    0x2B5351BB, 0x2C5351BA, 0x2C5351BB, 0x2D5351BA, 0x2DBB6FD8, 0x2E5351BA,
    0x2EB35348, 0x2F5351BA, 0x39582342, 0x3D475AED, 0x47300416, 0x47300696,
    0x47300716, 0x47300796, 0x4F965844, 0x50BB1AFC, 0x58C628EB, 0x5DD46C3C,
    0x63FDAE74, 0x678BB563, 0x682BD0C9, 0x683220D9, 0x6B8865BF, 0x6B8F1DE7,
    0x6B9195AF, 0x6CF2C090, 0x7706A885, 0x7778FE0C, 0x7955B078, 0x7AF6050E,
    0x7E642692, 0x7FE338E6, 0x80F587FA, 0x8408F6E9, 0x8408F769, 0x8AD6358B,
    0x9069B544, 0x98171023, 0x981710A3, 0x98171123, 0x981711A3, 0x98171223,
    0x981712A3, 0x981713A3, 0x98171723, 0x981717A3, 0x98175023, 0x981750A3,
    0x98175123, 0x981751A3, 0x98175223, 0x981752A3, 0x98175323, 0x981753A3,
    0x98175723, 0x9DEB7C3D, 0xA05351B8, 0xA05351BA, 0xA05351BB, 0xA084BF3C,
    0xA15351B8, 0xA15351BA, 0xA15351BB, 0xA51BDD31, 0xA85351BA, 0xA95351BB,
    0xAA5351BA, 0xAA5351BB, 0xAD5351B8, 0xAD5351BA, 0xAE5351B8, 0xAE5351BA,
    0xAF5351B8, 0xAF5351BA, 0xB625A0FA, 0xB829DD71, 0xB90D8B5E, 0xBAA7FBDD,
    0xBAAE3E28, 0xBAD6F337, 0xBBFB6A44, 0xBD99148C, 0xBF412DDC, 0xCD988282,
    0xCEF439C5, 0xD30838DF, 0xD308395F, 0xDD113383, 0xE95C2930, 0xEEC0052D,
    0xF375A40F, 0xF4418280, 0xFD1AFF2A, 0xFD955D4B,
};
static_assert(std::ranges::is_sorted(kNarratorEvents));

}  // namespace

bool ShouldMuteNarratorEvent(uint32_t event_id) {
  if (!std::ranges::binary_search(kNarratorEvents, event_id)) return false;
  // The host settings thread writes through the registry lock; a direct cvar reference would race it.
  const bool mute = ui::FastPostRaceMode() != 0 || rex::cvar::GetFlagByName("fm4_mute_narrator") == "true";
  REXLOG_DEBUG("World Tour narrator: {} event {:08X}", mute ? "muted" : "playing", event_id);
  return mute;
}

}  // namespace fm4_static_recomp
