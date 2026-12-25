# Pose files

A pose is a text file with one setting per line. Its name decides which skins use it: `mario.pose` is picked for `FitMario05.pac`. The longest name that matches wins.

Costumes with their own model usually share the fighter's pose. The few that don't have a small file with just the lines that differ, like `mario-doctor.pose`, and the main pose says when to use it with an `other` line.

Colours are linear light, z is up, and matrices are written row by row.

## Scene

| Line | Meaning |
| --- | --- |
| `size width height` | picture size that crops are measured in |
| `camera m1 ... m12 focal` | 3x4 camera matrix, then focal length divided by picture width |
| `ambient amount` | light from everywhere |
| `light x y z r g b angle shine shadow` | direction towards the light, colour, how wide it is in radians, strength of its shine, and 1 if it casts shadows |
| `crop csp/bp/stc left top right bottom` | what each picture shows |
| `usual body/head left top right bottom` | where the normal costume sits, so crops can follow bigger or smaller skins |
| `prop file` | extra mesh to add, such as a held item |
| `other file material` | pose file to add on top when the skin uses this material, up to four |

A pose can have up to four lights.

## Fighter

| Line | Meaning |
| --- | --- |
| `model m1 ... m12` | 3x4 matrix that places the model |
| `head bone` | bone the stock icon is cut from |
| `loose bone` | long hair to leave out of the stock icon, up to eight |
| `bone name r1 ... r9 [x y z]` | rotation matrix of a bone, and its position if that changes too |
| `hide bone` | hides the parts on a bone, by name or number |
| `omit material` | leaves out a material |
| `face normal posed` | swaps the normal face bone for another expression, if the skin has it |
| `look material layer su sv tu tv` | scale and position of an eye texture |
| `paint material r g b x y z` | flat colour and an offset, used for Mr. Game & Watch |

## More than one model

`actor -` starts another model, such as a partner. The lines after it belong to that model.

| Line | Meaning |
| --- | --- |
| `know bone` | picks a model that has this bone, up to four |
| `nth number` | which of the matching models to pick, from 0 |

Without `know`, the model with the most triangles is used.

## Converting CSProject scenes

    blender -b scene.blend -P tools/scene_to_pose.py -- output.pose [--like existing.pose] [--crops folder]

This copies the camera, lights, crops and bones from the scene. Your .blend isn't changed.

Some things only exist in the game's own model, like which parts are hidden by default or where the eyes look. `--like` copies those lines from a pose you already have for the same fighter. Without it you get the pose, but extra hands or faces might show up until you add the `hide` lines yourself.

The crops are found by themselves if the scene is still inside the CSProject folder. Otherwise, point `--crops` to the fighter's "Crops and Masks" folder.

A few things need fixing by hand:

- Stock icons use CSProject's framing. The poses in this repo were resized to match Project+, so copy the `crop stc` line from one of those if the head is the wrong size.
- Held items that aren't in the costume file, like Snake's gun, are skipped. The `.prop` files here were made separately.
- Zero Suit Samus's gun has no working rig in her scene, so its `model` line ends up wrong.
- If the whole fighter comes out too big or small, adjust `usual body`. Olimar needs this.
