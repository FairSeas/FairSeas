# Anchor watch: a real night, and the calibration

[The film](#a-real-night-in-30-seconds) · [Why the mark matters](#why-the-anchor-mark-matters) ·
[Adjust anchor location](#adjust-anchor-location) · [Calibration on 60 stays](#calibration-on-60-real-stays) ·
[Next: the boat's heading](#next-the-boats-heading) · [Limits](#limits)

How to use the Anchor screen is in the [display guide](../GUIDE.md#anchor-watch).

> **An aid, not a replacement for an anchor watch by the crew.** "Adjust anchor location" is new in version 2026.12.22c. It
> has been tested with recorded nights, not yet with the boat at anchor. Tests on the boat come next.

## A real night in 30 seconds

A recorded night at anchor that ended with a dragging anchor, played back on a FairSeas display: 14½ hours in 30 seconds.

<img src="anchor-replay.gif" width="480" alt="The Anchor screen during the replay: the boat swings, a new anchor location is suggested and accepted, and the drag alarm comes on">

| Clock in the film | On the screen |
|---|---|
| 20:50 | The boat has settled. The anchor watch starts where the boat is lying, not where the anchor is |
| 22:50 | After two hours of swinging, **Adjust anchor location** suggests a new spot for the anchor mark, 15 m to the south-west |
| | **Move** is tapped. The old mark stays in grey |
| Night | The boat swings from side to side. No false alarms |
| 10:40 | The anchor is creeping. The boat passes the 36 m circle and the drag alarm comes on |
| 11:23 | The boat has crept to 42 m from the mark. The film ends here |

Two minutes later the anchor let go, and the boat slipped to about 100 m from the mark. The alarm had come 45 minutes before.

**What is real and what is not**

- **Real:** the boat's movements and their times, from a phone's GPS track. The phone recorded a point for about every 10 m
  the boat moved, so the movement between points is estimated.
- **Example values:** rode (30 m) and depth (3.7 m). They were not recorded that night.
- **Changed:** the position. The track is played at an invented place, and the screen shows **SIM**.
- **The clock** is UTC; local time was 4 hours earlier. "x120" means 120 times faster than real time.
- **Filmed with a test version.** The same night with the finished 2026.12.22c: the suggestion comes about an hour later, the
  first alarm about 20 minutes earlier, and the scope reads 5:1 instead of 8:1, because it counts the bow height too.

## Why the anchor mark matters

A boat at anchor swings along an arc, and the anchor is at the **center** of that arc. If the watch is started after the
boat has settled back, the mark ends up **on** the arc instead. The boat then swings out of the circle on one side, although
the anchor is holding.

The night in the film with both answers, and the same 36 m circle (test version):

| | Move | Keep (calculated) |
|---|---|---|
| False alarms during the night | 0 | 5 |
| Lasting alarm | 10:40, the anchor is creeping | 09:49 |

With **Keep**, the last alarm looks just like the five false ones before it.

Dropping the mark as the anchor goes down avoids most of the problem.

## Adjust anchor location

<img src="suggestion.png" width="300" alt="Anchor screen with a purple circle, the text Adjust anchor location, 13 m SW, and the buttons Move and Keep">

*From a test; the yellow clock is not on the normal screen.*

Every half hour, the display fits a circle to the boat's track since anchoring. It suggests the center of that circle when
all of this holds:

| Check | Limit |
|---|---|
| Time | 07:00 to 23:00 on the display's clock, so you can answer before you sleep |
| Time at anchor | At least 1 hour |
| Track | At least 8 points, one for every 7 m moved, covering at least 60° of the circle |
| Fit | Within 3 m on average, and no point more than 6 m outside |
| Agreement | Two fits in a row within 5 m |
| Size | The circle is no larger than the rode allows |
| Worth it | The new spot is more than 10 m from the mark |

- **Nothing moves until you tap Move.** Keep leaves the mark where it is. One answer counts for all displays.
- **One suggestion for each anchoring.**
- **Never during a drag alarm.** A waiting suggestion is taken back when the alarm comes on, or when the later track no longer
  fits it.
- **Before you tap Move,** ask yourself if the anchor may be dragging. A slow drag and a slow swing can look the same.
- At 22:00, "Anchor mark not checked" means the boat has swung too little, or without a clear circle. The drag alarm works as
  usual.

The calculation is in [`anchor_spot.h`](../fairseas-display/anchor_spot.h).

**Asking for it yourself:** from version 2026.12.25f, **Adjust anchor** in the Anchor alarm pop-up shows a best guess at any time, says
how good it is, and lets you drag it before you tap Move. It weighs all the spots that fit the track, the rode and, with a compass,
the direction the bow pointed. The calculation is in [`anchor_guess.h`](../fairseas-display/anchor_guess.h).

## Calibration on 60 real stays

The limits above were chosen by playing back 60 recorded stays at anchor in time order, as if the display had been there.
The mark starts at the first recorded position, and the alarm distance is 41 m (135 ft).

**The rule in the display, all 60 stays**

| | Result |
|---|---|
| Got a suggestion | 29 of 60 |
| Moving the mark brought the farthest distance down | 24 of 29 |
| Moving the mark made the farthest distance larger | 4 of 29 |
| Stayed inside the circle after the move | 15 of 29 |

On the 44 stays where the boat was not moved, nights with an alarm went from 21 to 12.

**What this means:** the suggestion usually helps, but not always, and half of the stays get none. A useful suggestion is still
about 10 m from the anchor on average, on the 11 stays where the track shows the center clearly.

**Drags.** 241 slow drags (5 to 60 m an hour) were added to the quiet stays. In 16 of them the display suggested a new spot
after the anchor had already dragged 10 m or more. That is why the mark never moves by itself.

## Next: the boat's heading

GPS alone needs a wide swing before it can see the center. In enough wind the bow points at the anchor, so the heading and
the rode together could show the spot within the first hour. **This is a test on a computer. No display has it.**

The heading was not recorded on these stays. It was calculated: from the boat towards the anchor position that the whole track
gives afterwards, with compass errors, sheering and slack chain added.

| 36 stays with a clear final position, 41 m | In the display | GPS only, new calculation | With heading |
|---|---|---|---|
| Suggested the same day | 15 | 13 | **32** |
| Nights with an alarm (21 if the mark isn't moved) | 12 | 14 | **7** |
| Stays with more alarms than before | 3 | 1 | 2 |
| Suggested after 10 m or more of an added drag (174 drags) | 16 | 15 | **4** |

<a href="calibration-1.png"><img src="calibration-1.png" width="900" alt="Tracks of 36 stays, each with the boat's heading at the start and end as arrows, the alarm circle at the first position, and the circles after the suggestion with and without heading"></a>

- **Green arrow:** heading at the start. **Purple arrow:** heading at the end. Faint arrows were not used.
- **Dashed circle:** the mark at the first position. **Blue:** the rule in the display. **Orange:** with heading.
- **Cross:** the final anchor position that the heading is calculated from.

<details>
<summary>The other 24 stays: the real drag, unclear final positions, and stays where the boat was moved</summary>

<a href="calibration-2.png"><img src="calibration-2.png" width="900" alt="Tracks of the other 24 stays, drawn the same way"></a>

</details>

**Is it a fair test?**

- **Fair for** how early a suggestion comes and for the alarms: those are measured on the boat's real movement.
- **Not fair for** how close the mark gets to the anchor, because the heading is made from the answer. So that number is
  not given here.
- **Aimed 15 m wrong on purpose,** the mark ended about 10 m off, and 5 to 6 stays got more alarms than before. The compass has to
  be right: within about 10 degrees, in simulation.

**The next step** is real nights at anchor with measured heading and wind, before any of this goes into a display.

## Limits

- The limits were chosen on these same stays. New nights are needed to confirm them.
- Rode, depth and the place where the anchor went down were not recorded. The true anchor position is not known.
- Which stays had the boat moved was judged from the tracks. A few of the 36, such as stay 1, may have two anchor positions.
- Only one of the 60 is a real drag, stay 37, the night in the film. In this calibration the rule in the display made no
  suggestion that night: the circle was 41 m instead of 36 m, and the watch began at another moment than in the film.
- A mark in the wrong place can hide a drag, also with a wide circle.
- The stays are numbered. Dates and places are left out.
