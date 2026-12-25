# Costume Renderer

Renders the CSP, battle portrait and stock icon for a Brawl or Project+ costume straight from its .pac. It uses poses and lighting from CSProject.

## Usage

Drag your .pac files onto `render.exe`. The images get saved next to each .pac, so `FitMario05.pac` gives you:

- `FitMario05_csp.png` (256x320)
- `FitMario05_bp.png` (192x224)
- `FitMario05_stc.png` (64x64)
  
You can also run it from a command line:

    render FitMario05.pac FitNess02.pac -o output

`-o` sets the folder the images are saved to. The .pac files aren't moved or changed.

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
