# Costume Renderer

Renders the CSP, battle portrait and stock icon for a Brawl or Project+ costume straight from its .pac. It uses poses and lighting from CSProject.

## Usage

Drag your .pac files onto `render.exe`. The images get saved next to each .pac, so `FitMario05.pac` gives you:

- `FitMario05_csp.png` (256x320)
- `FitMario05_bp.png` (192x224)
- `FitMario05_stc.png` (64x64)

These are double the size the game uses, so scale them down by half before importing them. Running it again overwrites the old images.

The `poses` folder has to stay in the same folder as `render.exe`.

You can also run it from a command line:

    render FitMario05.pac FitNess02.pac -o output

`-o` is the folder to save to, which has to exist already. If it can't tell which fighter a costume is for, add `-f` and the name of a file in `poses`, like `-f mario`.

## Building

You only need to do this if you want to change the code. It has to be a 64-bit Intel or AMD PC.

### Windows

1. Install [MSYS2](https://www.msys2.org).
2. Open "MSYS2 UCRT64" from the start menu. The other MSYS2 shortcuts use different compilers, so make sure it's that one.
3. Install the compiler, make, zlib and git. Press enter if it asks anything:

       pacman -S make git mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-zlib

4. Download the code and build it:

       git clone https://github.com/crephobia/costume-renderer
       cd costume-renderer
       make

5. `render.exe` will be in the costume-renderer folder. To open that folder, run `explorer .`

The exe doesn't need MSYS2 to run. To share it, zip it up with the `poses` folder and `CREDITS.md`.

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

## Editing poses

The files in `poses` are plain text, so you can change the camera, lights and pose without rebuilding anything. [docs/poses.md](docs/poses.md) lists what each line does.

If you'd rather pose in Blender, `tools/scene_to_pose.py` turns a CSProject scene into a pose file. Close the scene first, then run this in the costume-renderer folder:

    blender -b Mario_Standard.blend -P tools/scene_to_pose.py -- mario.pose --like poses/mario.pose

Use the full path to `blender.exe` if it says blender isn't a command. [More on that here](docs/poses.md#converting-csproject-scenes).

## Credits

The poses, cameras and lighting are from CSProject, and the people who made them are listed in [CREDITS.md](CREDITS.md).

The code is MIT licensed. That doesn't cover the files in `poses`, since those are CSProject's work.
