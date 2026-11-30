# Super Mario Galaxy (010099C022B96000): the rewriter's patches of this game's own builds. dm/tools/patch_nso.py loads every
# profile's patches.py and applies those of a module's NSO build ID; CUTS, OBS and BINDING as described there ("Registered patches").
_OBS_MG_LE = 41   # OBS_MG_LE in dm/host/dm.h

CUTS = {
  # 1.3.1 (v327680) main: the swapchain assert at main+0x4d26e0 is a `brk #0` reached when the surface does not satisfy
  # the game's Switch-specific expectations (preTransform INHERIT; also its image-format/extent checks). On Android the
  # host shares the replay's swapchain, whose window, format and extent the phone chooses, so those values cannot be
  # reproduced exactly. Workaround (open): the trap's own function only reports the failure, so return from it.
  '9d08cadcbcc1cea428381745291f8bc2': [
    (0x4d26e0, 'fedeffe7', 'c0035fd6', 'swapchain assert trap → ret (workaround, open: the Android surface differs)'),
    (0x501420, 'fd7bbea9', 'c0035fd6', 'LightEvent spin at main+0x501420 → ret (workaround, open: the flag at +0x400 keeps being re-set, so the wait never ends)'),
  ],
}

# Bring-up trace of the LightEvent hand-off at main+0x836bc: x20 is the object, w8 the flag at +0x400 (just loaded),
# w9 the gate at +0x1553c. The gate only logs under DM_WAIT_TRACE and leaves every register untouched.
OBS = {
  '9d08cadcbcc1cea428381745291f8bc2': [
    (0x836c4, _OBS_MG_LE, '2a1f03e0', 'LightEvent hand-off after ldr w9, [x20, x9]: x20 object, w8 flag at +0x400, w9 gate at +0x1553c (hle_mg_le.c)'),
  ],
}

# How general each patch is and could be (dm/tools/docs_patches.py "Binding"): what, its binding now, the loosest it
# could have (goal), purpose, why; blocked or kept: why the gap stays open; checked: what was checked on game files.
BINDING = [
    {'what': 'swapchain assert trap → ret', 'now': 'build', 'goal': 'game', 'purpose': 'runtime',
     'why': "the game's own assert on console-only swapchain values; the host cannot make a phone surface report them exactly, so the trap is the only reachable place to change",
     'checked': 'the trap is `brk #0` at main+0x4d26e0 in the 1.3.1 build whose ID is the row above; no other build on hand',
     'blocked': 'open: the values the game wants are only partly reproduced by the direct-Vulkan front end'},
    {'what': 'LightEvent spin → ret', 'now': 'build', 'goal': 'game', 'purpose': 'runtime',
     'why': "the game's own wait on a flag several of its paths keep re-setting; no host service is on that path",
     'checked': 'the spin at main+0x501420 is entered by a tail branch from main+0x4c23e0, so a ret returns to its caller with registers intact; the flag writers were located with a dynamic write-watch',
     'blocked': 'open: which path re-asserts bit 31 is still unknown; skipping the wait may race the hand-off'},
]
