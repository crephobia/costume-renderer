# Pose files

A pose is a text file with one setting per line. Its name decides which skins use it: `mario.pose` is picked for `FitMario05.pac`. The longest name that matches wins.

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

A pose can have up to four lights.

## Fighter

| Line | Meaning |
| --- | --- |
| `model m1 ... m12` | 3x4 matrix that places the model |
| `head bone` | bone the stock icon is cut from |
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
