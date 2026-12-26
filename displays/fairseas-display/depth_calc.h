#pragma once
// Depth from the waterline, for the scope and the alarm distance (item 389, 26 Dec 2026). The depth screens show the water
// under the keel; the rode goes from the bow to the bottom, so its sums need the whole depth. Pure sums, no display code:
// also built and tested on a PC. All in metres, NAN = not known.
//   surf  measured from the surface, trans from the sounder, keel from the keel
//   s2t   surface to sounder, t2k sounder to keel, draft surface to keel
// The sounder's own depth below the surface is small: not known = 0. The draft isn't: with only a depth below the keel and
// no draft the answer is "not known", never the smaller number, which would show more scope than there is.
#include <math.h>
static inline float depthFromSurface(float surf, float trans, float keel, float s2t, float t2k, float draft) {
  if (!isnan(surf)) return surf;
  if (isnan(s2t) && !isnan(draft) && !isnan(t2k) && draft >= t2k) s2t = draft - t2k;
  if (!isnan(trans)) return trans + (isnan(s2t) ? 0 : s2t);
  if (isnan(keel)) return NAN;
  if (!isnan(draft)) return keel + draft;
  if (!isnan(t2k)) return keel + t2k + (isnan(s2t) ? 0 : s2t);
  return NAN;
}
