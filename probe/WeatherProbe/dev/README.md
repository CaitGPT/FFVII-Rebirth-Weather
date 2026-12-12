Dev scripts the probe ran during probe 1 (2026-12-11), dropped into the installed mod folder:

- `onrestart.lua`: run by `main.lua` inside the `ClientRestart` hook (game thread), the only place the probe loads
  assets. Applies overcast and the cutscene rain.
- `fx.lua`: `FX(key, path, scale, zoff)` toggles a Niagara system on the player pawn.
- `preload.lua`, `look.lua`: early tries (preloading outside the hook, which crashed once; camera framing, which the
  game ignores). Kept for the record, not for reuse.
