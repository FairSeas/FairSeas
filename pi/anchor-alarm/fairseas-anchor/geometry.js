// Chain as a straight, tight line from the anchor up to the bow: the farthest the boat can normally get.
// Metres. boat = { bowHeight, gpsToBow }. Depth from the waterline.
'use strict'
exports.reach = function (rode, depth, boat) {   // GPS to anchor; null when the rode can't reach the bottom
  const h = depth + boat.bowHeight
  return rode > h ? Math.sqrt(rode * rode - h * h) + boat.gpsToBow : null
}
exports.scope = (rode, depth, boat) => rode / (depth + boat.bowHeight)
// what the alarm is set to, the same rule as on the displays: the rode + 20%, and never less than 5 m beyond the farthest the
// GPS can get. Whole metres, because the displays use those, and inside their limits
exports.alarmAt = (rode, reach) => Math.min(150, Math.max(10, Math.round(Math.max(rode * 1.2, reach + 5))))
