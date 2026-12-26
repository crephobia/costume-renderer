# Costume Renderer

Renders the CSP, battle portrait and stock icon for a Brawl or Project+ costume straight from its .pac. It uses poses and lighting from CSProject.

## Usage

Drag your .pac files onto `render.exe`. The images get saved next to each .pac, so `FitMario05.pac` gives you:

- `FitMario05_csp.png` (128x160)
- `FitMario05_bp.png` (48x56)
- `FitMario05_stc.png` (32x32)
  
You can also run it from a command line:

    render FitMario05.pac FitNess02.pac -o output

`-o` sets the folder the images are saved to.

For bigger renders, add:

- `-large` for 256x320, 192x224 and 64x64
- `-hd` for 512x640, 384x448 and 128x128, meant for HD texture packs

`-tuned` adjusts the lighting and colours to look closer to the original Project+ icons.

`-norim` turns off the light from behind.

### Settings

Open `settings.txt` next to `render.exe` to change the lights, shine, shadows, colours, sharpness, stock icon outline and more. It gets used every time you render, including when you drag files.

The same names work in a command line, and those win over the file:

    render FitNess02.pac -shine 0 -outline 2

## Building

### Windows

1. Install [MSYS2](https://www.msys2.org).
2. Open "MSYS2 UCRT64"
3. Install the compiler, make, zlib and git. Press enter if it asks anything:

       pacman -S make git mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-zlib

4. Download the code and build it:

       git clone https://github.com/crephobia/costume-renderer
       cd costume-renderer
       make
   
### Linux

On Ubuntu or Debian:

    sudo apt install git build-essential zlib1g-dev
    git clone https://github.com/crephobia/costume-renderer
    cd costume-renderer
    make
    ./render FitMario05.pac

To build the Windows exe from Linux:

    sudo apt install gcc-mingw-w64-x86-64 libz-mingw-w64-dev
    make CC=x86_64-w64-mingw32-gcc

## Credits

The poses, cameras and lighting are from CSProject, and the people who made them are listed in [CREDITS.md](CREDITS.md).

The code is MIT licensed.
