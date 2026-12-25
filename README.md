# Costume Renderer

Makes the character select, battle portrait and stock pictures for a Super Smash Bros. Brawl or Project+ skin from its `.pac` file. No Blender or game files needed, and a skin takes a fraction of a second.

## Use

Drag one or more `.pac` files onto `render.exe`. The pictures land next to each skin:

| File | Picture | Size |
| --- | --- | --- |
| `FitMario05_csp.png` | character select | 256x320 |
| `FitMario05_bp.png` | battle portrait | 192x224 |
| `FitMario05_stc.png` | stock icon | 64x64 |

They are twice the size the game uses, so halve them before putting them in a build.

From a terminal:

```
render [-o folder] [-f fighter] [-p poses] skin.pac ...
```

- `-o` puts the pictures in an existing folder instead
- `-f` names the fighter, for skins it can't be read from
- `-p` uses another poses folder

Pictures that already exist are replaced. Keep the `poses` folder next to the program.

## Build

Needs GCC, Make and zlib. On Windows, use the MinGW versions from MSYS2.

```
make
```

To build the Windows program from Linux:

```
make CC=x86_64-w64-mingw32-gcc
```

Only x86-64 processors are supported.

## Poses

Each fighter has a text file in `poses` with its pose, camera, lights and framing. [docs/poses.md](docs/poses.md) explains the format.

## Credits

The poses come from CSProject. See [CREDITS.md](CREDITS.md).

## License

The code is under the [MIT license](LICENSE). The files in `poses` are based on CSProject and are not covered by it.
