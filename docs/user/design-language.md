# Designing a theme

> Tactile, haptic imagery with diegetic verisimilitude that makes a peripersonal space equally appealing to young and
> old: a bit professional, a bit quirky, a bit polished. A sense of object presence grounds the interface, subtle and
> complementing the interface's purpose without distracting from it: something that can sit in the corner of the eye
> without demanding attention, and still be pleasing to look at.

The design brief for the Skeudoindustrial theme asks for two qualities
that are easy to lose in each other's company. A window should have
a personality you recognize out of the corner of your eye. While you
work, your attention should go almost entirely to the information.

GUI.Forms is still developing its own design language. This article
explores one direction. The [theme language](theme-language.md)
describes the operators and properties a sheet can use today.

## Where the eye finds information

Imagine a heat map of local visual entropy over a mixer. Every letter,
tick, gleam, seam and change of texture contributes some variation.
Where would you want the heat? Along the scale, in the changing
values, at the position of the faders and in the one channel that
has begun to clip. The expanse of material behind them should register
faintly, even when it has a recognizable finish.

Try putting a fine brushed texture on the panel. At arm's length
the grain may be nearly invisible. Repeat it at full contrast behind
twelve channels and the panel begins to compete with the scales.
Reduce the difference between its lightest and darkest strokes.
Bring the grain out where the light catches a bevel. The material
remains legible to someone who looks for it.

A map measures variation. A single solid lamp can carry the most
important information in the window. Check the design by asking
someone to find the overloaded channel while adjusting another one.

## The pleasure of a physical object

Contrast alone can distinguish the active button from its neighbours.
It has little to say about what pressing it might feel like. A key
seated in a narrow recess, with a bright lip and a contact shadow,
suggests travel before anyone touches it. Press the key and the lip
sinks below the rim. The letter stays legible. A lamp behind the key
can stay lit after the finger has left it.

The animated icons of Windows 98, the glass and edge lighting of Vista
and the turning ring of Windows 7 gave small actions recognizable
character. Windows Media Player skins and the work published on
WinCustomize went further. A designer could give an entire player the
appearance and manners of a particular instrument. Recreating that
freedom in a reusable theme means deciding which details belong to
the material, which belong to a movable part and which report state.

Give the whole instrument one light source. Set legends on keys and
readings in displays. Let a small mechanical movement distinguish a
latched control from a momentary one. A theme can be playful in the
way a switch settles and thoroughly conventional about tab order.

## What the finish costs

A carefully drawn stationary bezel can be cheaper over a minute of
use than a faint reflection that sweeps continuously across the panel.
The first can live in a retained picture. The second keeps asking for
new frames. Spend the work where a change has meaning. Test a moving
needle with the dial held still, then with the entire dial redrawn.
Compare the affected area and the time to return to idle.

## Test one decision at a time

| Question | Study | Keep the treatment when… |
|---|---|---|
| Where does the eye land? | Compare an idle window with one changed value at thumbnail size. | You can locate the change and still read the surrounding data at full size. |
| What can I press? | Compare a label, a button, its pressed state and keyboard focus in grayscale. | Shape and focus remain legible without hue. |
| What moved? | Compare the first and last frame with motion disabled. | The final frame communicates the outcome on its own. |
| What did it cost? | Repeat the interaction at the same scale and window size. Compare damaged area, frame time and idle redraws. | Extra work stays near the changed control and ends with the transition. |

Begin with the [control parts](theme-control-parts.md) and
[fill operators](theme-fills.md). Check the result in light, dark and
forced contrast where available. Declare [depth relations](theme-depth-checks.md)
to catch regressions. A successful compile checks declared relationships.
The final decision still depends on the task and the rendered window.
