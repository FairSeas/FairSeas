// Chain as a straight, tight line from the anchor up to the bow: the farthest the boat can normally get.
// Metres. boat = { bowHeight, gpsToBow }. Depth from the waterline.
'use strict'
exports.reach = function (rode, depth, boat) {   // GPS to anchor; null when the rode can't reach the bottom
  const h = depth + boat.bowHeight
  return rode > h ? Math.sqrt(rode * rode - h * h) + boat.gpsToBow : null
}
exports.scope = (rode, depth, boat) => rode / (depth + boat.bowHeight)
// what the alarm is set to: whole metres, because the displays use those, and inside their limits
exports.alarmAt = (reach, margin) => Math.min(150, Math.max(10, Math.round(reach + margin)))
