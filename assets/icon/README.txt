Tamago for Windows product icon

Design: upright egg, blue/ivory shell, W-shaped crack, yellow accent.
Source: tamago-egg-w-v1.png (RGBA), generated with OpenAI image generation.
Adopted by the project owner on 2026-12-15.

The ICO contains PNG frames at 16, 20, 24, 32, 48, 64, 128 and 256 pixels.
It is embedded as icon resource 101 in the IME DLL, settings and word-registration EXEs.
The profile is registered with ITfInputProcessorProfileMgr::RegisterProfile,
using negative resource ID -101 in the installed IME DLL.
The TSF registration includes GUID_TFCAT_TIPCAP_SYSTRAYSUPPORT.
The chooser shows the branding icon, but the taskbar can still show the Japanese
language abbreviation on some Windows installations. This is not resolved.
The separate input-state indicator (あ/A) is unchanged.

Rebuild on Windows (new output filename required):
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts\windows\convert-product-icon.ps1 -Source assets\icon\tamago-egg-w-v1.png -Destination new-icon.ico

Conversion only scales/encodes the adopted artwork and preserves transparency.
The product_icon test loads every embedded size and checks transparent/opaque pixels.
