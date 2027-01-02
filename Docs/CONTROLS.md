# Original controls and combinations

These are logical pad buttons. The optional `input.json` file maps physical
inputs to them. In Enhanced, L1/R1 switches all eight categories in Config.
Up/Down selects a setting, Left/Right or Circle changes it, Cross returns
to the command list and Triangle closes the menu. Enable **Config > Prompts >
Button guide** and press
**Square** in Config for the short reference. Left/Right changes pages;
Cross returns. This does not replace Quick Manual.

| Pad | Default keyboard | Field use |
|---|---|---|
| D-pad | Arrows | Move; adjacent directions give diagonals. |
| Square | Z | Jump in place, or jump in the direction of travel. |
| R2 | 3 | Hold with direction to walk. Add Square to jump at walking speed rather than running speed. Action poses can restrict jumping. |
| Cross | X | Interact with what you face. Open a door, then walk through. Also puts a drawn weapon away. |
| Circle | C | Draw a weapon or start targeting when ready. Confirm in menus. |
| Triangle | S | Open commands. Cross or Triangle backs out of most menus. |
| L1 / R1 | Q / E | Orbit left or right. Holding both does not start another turn. Target pages can take these buttons instead. |
| Select | Backspace | Switch between the original zoom distances. |
| Start or R3 | Enter or stick click | While standing and free, enter first-person view. Look with directions; Cross, Start or R3 leaves it. Not a two-button chord. |
| L2 | 1 | Hold to display the shortcuts below. |

R3 and L3 have no default keyboard key. In original analog mode a large
right-stick deflection can also signal R3. The left stick moves Ashley.

## Button prompts (Enhanced)

In **Config > Prompts**, choose **Active** to show the primary binding for the
keyboard or active controller. Use a mapped key or the controller to
switch. Menu clicks and wheel input use the keyboard legend. The button
guide, HUD editor, file picker and button icons follow the effective layout,
including custom swaps. The editor shows the device you selected, even
when navigating with a different one. The original Quick Manual's illustrations and prose
describe the original controller. **Original** restores the original
symbols without changing your bindings.

Small icons abbreviate keys: **SP** is Space, **TB** is Tab, **SH** is
Shift, **CT** is Ctrl, **EN** is Enter and **BK** is Backspace. A dash
indicates an unbound action. Other aliases still work. Controller labels
depend on what the driver reports to SDL, not the case or adapter brand.

## Custom bindings (Enhanced)

In **Config > Controls > Edit controls**, use Left/Right on **Device** to choose keyboard
or controller. Scroll with Up/Down to see each action and its active inputs,
primary first. With WASD enabled, for example, **Jump** shows **Space / Z**.

Select an action with Circle to preview the **Custom** layout. Hold Left/Right
to browse inputs. Circle saves the displayed change or confirms the named
swap; Cross cancels. An unbound action needs a free key. **Reset to original**
restores both devices after a second confirmation.

Set **Config > Controls** to **Custom** to use the edits or **Original** to
return to the file bindings. A held input must be released before its new
action can fire. The game saves custom controls as `input-custom.json`
beside the Enhanced preferences, separately from `input.json`. Extra
aliases remain available. All controller actions and keyboard actions
except the two stick clicks must remain bound. Invalid custom files are
not overwritten. Vanilla and Combat Lab keep their own original bindings.

**Config > Controls > Dead zone** sets both sticks to Original or a circular threshold
from 10% to 30%. Choose the smallest value that keeps a resting stick still.
Center both sticks after changing this. The setting changes the response,
not Ashley's walk or run speed.

## Gear shortcuts (Enhanced)

Both shortcuts start Off. In **Config > Equipment > Gear pins**, choose **On**. Open **Items >
Equip**, then the weapon or shield list. Press **Select** (Backspace by
default) to pin or unpin the highlighted item. The number on the right is
its position in that rotation. Weapons and shields each have four numbers.
Removing one frees that number without renumbering the rest.

- While standing free in the field, D-pad Left/Right cycles pinned weapons;
  Up/Down cycles pinned shields. Move with the left stick or keyboard.
  Menus, first person, L2 shortcuts and targeting keep their normal controls.
- A dark green name appears above a white class / affinity / type line. It uses
  the highest equipment ratings, including gems, and the blade's actual
  attack type or the shield's strongest defense type.
- Tap several times to preview a choice. A sheathed swap settles after about
  a third of a second and stays sheathed. Battle Mode allows another half
  second for more taps. Ashley then puts the old gear
  away and draws the new gear before targeting is available again.
  A two-handed weapon puts the shield away. Returning to a one-handed
  weapon restores that shield if still available in the session.

**Config > Equipment > Armor sets** is independent. Hold R2 at rest to pause the field.
Keep holding it and press a direction or face button to equip a set.
Dim names are empty. Release R2 to dismiss the picker without selecting.

- **L1**, then a slot: store your worn armor and accessory. Keep R2 held
  through Circle to confirm; Cross cancels. Missing pieces are reported
  and skipped on recall. A slot empty when stored is cleared on recall.
- **R1**, then a slot: release R2 once the weapon keyboard opens. Start
  reviews the name; confirm Yes to save. Four-set profiles keep their names
  and contents on the directional diamond. The other four use face buttons.

**On** leaves walking unbound. In **Config > Controls > Edit controls**, highlight
**Armor sets**. Left/Right toggles hold-to-walk on the same input; confirm
to remap the input. With **On + walk**, start moving as you hold R2 to
walk, or stay still a little longer to open the picker.
Off restores original R2 walking. The soft reset combination is unchanged.

Pins and sets are kept beside the Enhanced preferences in `gear-shortcuts.json`,
not in native saves or memory cards. The profile is shared across saves;
references require matching carried slots and gear. Unavailable pins are
skipped. Pin an item again if its slot or assembly changes.

## Modern camera (Enhanced)

Choose **Config > Camera > Modern** to freely rotate and pitch the field
camera with the right stick. L1/R1 also turn continuously. Hold L3 to
zoom out or R3 to zoom in; release at any intermediate distance. Zooming
past the original near preset gradually shifts to a shoulder view. Chests
and traps briefly take over the aim without changing your zoom. Select
returns to the original zoom presets. Start still enters first-person view
when available. Use the right stick to look, then Start or Cross to exit.
**Camera speed** offers Slow, Normal, Fast and Very fast. **Invert** adjusts
the axes independently. While choosing a target, limb or area, the right
stick still turns and tilts the camera, L3 zooms out and R3 zooms in.
L1/R1 still change pages when the target list spans multiple pages.
Once you commit the action, tracking keeps your zoom but locks camera input.
Choose **Default** to return to the original controls.

Target selection and event cameras keep their original controls. Intermediate
zoom is a view adjustment, not a new zoom value in your save file. The
camera preferences are kept between launches; the temporary zoom resets
when changing modes or starting another session.

## Keyboard and mouse (Enhanced)

Turn on **Config > Controls > WASD + mouse**. This is separate from the controller
camera. The original keyboard returns when you turn it off. If you selected
Custom and edited the keyboard, your custom keyboard wins over the WASD
preset. Your first keyboard edit with WASD on starts from those assignments;
the saved layout then keeps them even if you turn WASD off. Pad-only edits
do not prevent WASD.

| Input | Action |
|---|---|
| W A S D or arrows | Move or navigate |
| Space or Z | Jump / Square |
| E, X or Escape | Interact, put the weapon away or back / Cross |
| F or C | Draw weapon, attack or confirm / Circle |
| Tab | Commands / Triangle |
| Q / R | L1 / R1 |
| Left Ctrl or 1 | Shortcuts / L2 |
| Left Shift or 3 | Walk / R2 |
| Enter / Backspace | Start / Select |
| Page Up / Page Down | L3 / R3 |

In exploration **drag left** to turn Ashley in place. **Drag right** to
orbit the camera without walking. **Hold both** to move forward with the
camera and drag to rotate and pitch. Stick and direction input take priority
over mouse movement. Scroll to zoom. In first-person view move the mouse
to look and right-click to leave.

In menus, scroll to move the selection, left-click to confirm the selected
row or right-click to go back. These are commands, not point-and-click
hit tests. The HUD editor uses its own drag and wheel controls. Mouse input
is foreground-only, even with Background pad On.

## HUD editor (Enhanced)

Open **Config > Interface > Edit HUD**. The gold outline marks the selected widget;
faint outlines reserve space for inactive widgets. Health, magic, risk,
body condition, buffs, battle mode, minimap and timer have independent
positions and sizes. Status icons and their count move together.
The grid extends to both sides of a wide field. Side widgets keep their
distance from the nearest edge; switching temporarily to a narrower view
fits a saved layout on screen without overwriting it.

| Input | In the editor |
|---|---|
| L1 / R1 | Select previous / next, including hidden or overlapping items. |
| D-pad or left mouse drag | Move within the active UI area. Free movement is one pixel per step. |
| L2 / R2 or wheel | Shrink / enlarge the selection (75% to 200%). |
| L3 | Cycle short, long and hidden Weapon Status samples at the in-game position. Samples are not saved. |
| Square | Cycle the grid through 4, 8, 16 pixels and Off. |
| Select | Switch between snapping and free placement. Turning off the grid disables snapping. |
| Triangle | Show or hide gauge text labels. Numeric values stay visible. |
| Start twice | Restore the entire draft to defaults. |
| Circle / Cross | Save and use this layout / discard the draft. |

**HUD layout > Original** suspends customization without deleting
`hud-layout.json`. Commands and Options keep your field layout. Options
draws the Body diagram behind its Information panel. Other submenus use
stock widget positions until you return. Main-menu rows, prompts, dialogue
and targeting are never repositioned. A damaged
layout is not overwritten: move it aside and restart
to edit from defaults.

## Shortcuts while exploring

When Ashley is ready and a menu is not already pending, **hold L2 first**.
Press one other button while the shortcuts are up. Release L2 to cancel.
Unavailable schools, abilities and actions stay locked. Simultaneous choices
are checked in the order shown, not combined into a new action.

| L2 plus | Shortcut |
|---|---|
| Circle | Warlock |
| Triangle | Shaman |
| Square | Sorcerer |
| Cross | Enchanter |
| Up | Items |
| Down | Break Arts |
| Right | Chain Abilities |
| Left | Defense Abilities |
| Start | Data at an active save point (Enhanced, **Config > Controls > Data shortcut**) |
| L1 | Quick Save at an active save point (Enhanced, **Config > Controls > Quick files**) |
| R1 | Quick Load at an active save point (same option) |

Data shortcut starts Off. Stand still with the weapon sheathed. It opens
the regular Data menu, not a slot. Cancel to return to the field.

Quick files also starts Off and requires the same safe stance. Both prompts
start on No. Choose Yes with Up or Down, then Circle, or cancel with Cross.
Loading discards unsaved progress. The quick file and its previous backup
live under `quick` in the save folder, separate from normal slots, containers
and Continue. An unreadable primary can be recovered from its valid backup.

## Combat and screens

- **Boss intro skip (Enhanced):** enable it in **Config > Controls**, then
  hold Start for half a second during a supported introduction. The screen
  goes black while the rest of the event runs. This works in Hall of
  Sacrilege, The Hero's Winehall, The Smeltry, Bazaar of the Bizarre and
  Fear of the Fall. It never skips the battle. Other scenes retain their
  original Start behavior.
- **Area targeting:** move across the ground with directions. Hold Square
  and use Up/Down to adjust height where allowed. During pitch selection
  Up/Down already changes height. L2 cycles groups in the target list.
- **Chains and defense:** press an assigned Square, Triangle or Circle at
  the cue. Alternate slots; holding a button or repeating the previous
  slot is not a follow-up. Simultaneous presses resolve Square, Triangle,
  then Circle, not multiple abilities.
- **Map and Bestiary viewer:** right stick rotates. Otherwise hold L2 and
  move the left stick or D-pad to rotate, or hold R2 with Up/Down or the
  left stick vertically to zoom. L2 wins over R2. On the map, directions
  alone pan and Start restores the room view.
- **Status:** hold L2 with directions in limb selection, or Square with
  directions in the status-effect list, to rotate the preview.
- **Quick Manual:** Square + Up/Down turns whole pages instead of scrolling
  lines. A fresh press at either end wraps.
- **Inventory and container categories:** L1 or Left goes back, R1 or Right
  goes forward. Combining a direction with its matching shoulder does not
  double-step. Opposing groups cancel. Both shoulders together suppress
  ordinary paging in equipment details, container details, status, map
  and bestiary, and suppress cursor movement while renaming.

## Soft reset

**L1 + L2 + R1 + R2 + Start + Select** (Q + 1 + E + 3 + Enter + Backspace
by default) resets when the game permits it. Complete the chord with a
fresh press. Holding an already complete chord does not retrigger it.
**Unsaved progress can be lost.** This is not a save or a desktop exit.
