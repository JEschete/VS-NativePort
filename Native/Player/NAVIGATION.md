# Desktop Navigation

Desktop Continue accepts `--debug-zone-jump tick:zone:room:x:z` for bounded
content verification. After 30 stable field-control ticks it performs the
scripted location transition and runs the destination's original entry events.
It does not edit saved progress, flags, HP, inventory or loadout. The Player
requires an unchanged native save and a frame budget long enough to reach the
jump.

When runtime geometry has no supported route to a physical door, the Player
falls back to bounded direct walking with ordinary controller input. A room
transition releases held input and waits up to 30 seconds for a fresh native
frame; the route still requires observing the authored destination.
