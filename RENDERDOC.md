# RenderDoc capture

The proxy can load RenderDoc before the game creates its D3D12 device. Then the RenderDoc capture keys work in the game.

## Enable

1. Install RenderDoc 1.x (the API 1.6.0 or newer).
2. Do one of these steps:
   - Start `game_dx12_ship_replay.exe` with `-renderdoc`.
   - Set `renderdoc=1` in `mw120rproxy.ini`.
3. Optional: if RenderDoc is not in the default install folder, set `renderdoc_path` in `mw120rproxy.ini`. The value is the RenderDoc folder or the full path of `renderdoc.dll`.

The proxy finds `renderdoc.dll` in this order:

1. A `renderdoc.dll` that is already in the process (the game was started from the RenderDoc UI).
2. `renderdoc_path` from `mw120rproxy.ini`.
3. The RenderDoc install folder from the registry (`HKLM\SOFTWARE\Classes\RenderDoc.RDCCapture.1\DefaultIcon`).
4. `%ProgramFiles%\RenderDoc\renderdoc.dll`.

`mw120rproxy.log` has `[RenderDoc]` lines. They show the loaded DLL, the API version and the capture path.

## Capture

1. Go to the scene in the game.
2. Push F12 or PrintScreen. RenderDoc captures the next frame.
3. Captures go to `renderdoc\mw120r_*.rdc` in the game folder.
4. Open the `.rdc` file in `qrenderdoc.exe`. You can also use File > Attach to Running Instance in `qrenderdoc.exe` to see the captures of the running game.

## Known problems

- The game uses Arxan anti-tamper. RenderDoc patches the import tables of the loaded modules. If the game closes or crashes at startup with `-renderdoc`, start it without the flag and report the log.
- If a capture fails or does not replay, disable ray-traced shadows in the game settings. Old RenderDoc versions do not support DXR.
- Close other overlays (Steam, Discord, MSI Afterburner, ReShade) before a capture. Two D3D12 hooks in one process can crash the game.
- A capture of a D3D12 frame is large (often 1 GB or more) and takes some seconds. The game freezes during the capture.
