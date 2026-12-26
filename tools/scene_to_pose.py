import argparse
import collections
import glob
import os
import re
import sys

import bpy
import numpy as np
from mathutils import Matrix, Vector

AMBIENT = 0.112805  # matches the grey world every csproject scene has
MODEL_LINES = ("other", "know", "nth", "omit", "hide", "face", "swap", "look", "paint", "loose")


def format_numbers(values, digits=5):
    return " ".join(f"{round(float(v), digits):.6g}" for v in values)


def flatten(matrix, columns):
    return [matrix[row][column] for row in range(3) for column in range(columns)]


def get_shown_meshes(layer):
    shown = set()

    def visit(node, hidden):
        hidden = hidden or node.exclude or node.collection.hide_render or node.holdout or node.indirect_only
        if not hidden:
            shown.update(o for o in node.collection.objects if o.type == "MESH" and not o.hide_render)
        for child in node.children:
            visit(child, hidden)

    visit(layer.layer_collection, False)
    return sorted(shown, key=lambda o: o.name)


def find_armature(mesh):
    for modifier in mesh.modifiers:
        if modifier.type == "ARMATURE" and modifier.object:
            return modifier.object
    parent = mesh.parent
    while parent and parent.type != "ARMATURE":
        parent = parent.parent
    return parent


def count_triangles(mesh):
    return len(mesh.data.loops) - 2 * len(mesh.data.polygons)


def group_by_armature(meshes):
    groups = collections.defaultdict(list)
    for mesh in meshes:
        armature = find_armature(mesh)
        if armature:
            groups[armature].append(mesh)
        else:
            print(f"skipped {mesh.name} because it has no armature")
    triangles = {a: sum(count_triangles(m) for m in meshes) for a, meshes in groups.items()}
    order = sorted(groups, key=lambda a: (-len(a.pose.bones), -triangles[a]))
    return {armature: groups[armature] for armature in order}


def is_loose(mesh):
    rigs = [m for m in mesh.modifiers if m.type == "ARMATURE"]
    return bool(rigs) and not any(m.object for m in rigs)


# held items can hang off an armature without following any of its bones
def is_stiff(mesh):
    return mesh.parent_type != "BONE" and not any(m.type == "ARMATURE" for m in mesh.modifiers)


def get_family(bone):
    return {bone.name} | {child.name for child in bone.children_recursive}


def get_weights(mesh, vertex, names):
    if mesh.parent_type == "BONE":
        return {mesh.parent_bone: 1}
    return {names.get(g.group): g.weight for g in vertex.groups}


# the deepest bone that still moves most of what the stock icon shows
def find_head(armature, stock_meshes):
    bones = armature.data.bones
    weight = collections.Counter()
    for mesh in stock_meshes:
        names = {g.index: g.name for g in mesh.vertex_groups}
        for vertex in mesh.data.vertices:
            weight.update(get_weights(mesh, vertex, names))
    total = sum(weight.values())
    holders = [b for b in bones if total and sum(weight[n] for n in get_family(b)) >= 0.6 * total]
    head = max(holders, key=lambda b: len(b.parent_recursive), default=bones[0])
    if "HeadN" in bones and (not total or "HeadN" in get_family(head)):
        return bones["HeadN"]
    return head


class Camera:
    def __init__(self, scene):
        data = scene.camera.data
        self.width, self.height = scene.render.resolution_x, scene.render.resolution_y
        self.matrix = scene.camera.matrix_world.normalized()
        longest = max(self.width, self.height)
        self.focal = data.lens / data.sensor_width * longest
        self.shift = (data.shift_x * longest, -data.shift_y * longest)

    def project(self, points):
        inverse = np.array(self.matrix.inverted())
        x, y, z = (points @ inverse[:3, :3].T + inverse[:3, 3]).T
        return np.stack([self.width / 2 - x * self.focal / z, self.height / 2 + y * self.focal / z], 1)


def get_box(points):
    return [*points.min(0), *points.max(0)]


# where the body and head end up in the picture
def measure(camera, groups, head_armature, head):
    graph = bpy.context.evaluated_depsgraph_get()
    family = get_family(head)
    body_points, head_points = [], []
    for armature, meshes in groups.items():
        for mesh in meshes:
            if count_triangles(mesh) <= 2:
                continue  # flat glows and flares would make the body look bigger
            posed = mesh.evaluated_get(graph).to_mesh()
            points = camera.project(np.array([mesh.matrix_world @ v.co for v in posed.vertices]))
            body_points.append(points)
            if armature != head_armature:
                continue
            same = len(posed.vertices) == len(mesh.data.vertices)
            names = {g.index: g.name for g in mesh.vertex_groups}
            for point, vertex in zip(points, mesh.data.vertices if same else posed.vertices):
                weights = get_weights(mesh, vertex, names)
                if sum(w for name, w in weights.items() if name in family) >= 0.5:
                    head_points.append(point)
    body = np.concatenate(body_points)
    return get_box(body), get_box(np.array(head_points) if head_points else body)


def find_crops(scene_path):
    fighter = os.path.dirname(os.path.dirname(scene_path))
    root = os.path.dirname(os.path.dirname(fighter))
    return os.path.join(root, "Renders and Cosmetics", os.path.basename(fighter), "Crops and Masks")


# crop pictures are see through where the final picture is
def read_crop(folder, kind, camera):
    paths = sorted(glob.glob(os.path.join(glob.escape(folder), f"*_{kind}_Crop.png")))
    if not paths:
        sys.exit(f"no {kind} crop in {folder}")
    if len(paths) > 1:
        print(f"using {os.path.basename(paths[0])} out of {len(paths)} {kind} crops")
    image = bpy.data.images.load(paths[0])
    width, height = image.size
    alpha = np.array(image.pixels[:]).reshape(height, width, 4)[::-1, :, 3]
    y, x = np.where(alpha < 0.5)
    left, top = camera.shift
    return [x.min() + left, y.min() + top, x.max() + 1 + left, y.max() + 1 + top]


def write_light(light):
    towards = (light.matrix_world.to_3x3() @ Vector((0, 0, 1))).normalized()
    data = light.data
    colour = [c * data.energy for c in data.color]
    return (
        f"light {format_numbers(towards)} {format_numbers(colour)} "
        f"{data.angle:.4g} {data.specular_factor:.3g} {int(data.use_shadow)}"
    )


# each bone is written as its turn from rest and how far that pulls it off its parent
def write_bones(armature):
    turns = {b.name: b.matrix @ b.bone.matrix_local.inverted() for b in armature.pose.bones}
    lines = []
    for bone in armature.pose.bones:
        turn = turns[bone.name]
        parent = turns[bone.parent.name] if bone.parent else Matrix()
        rest = bone.bone.matrix_local.translation
        move = turn @ rest - parent @ rest
        turned = max(abs(a - b) for a, b in zip(flatten(turn, 3), flatten(parent, 3))) >= 1e-4
        moved = move.length >= 1e-3
        if turned or moved:
            line = f"bone {bone.name} {format_numbers(flatten(turn, 3))}"
            lines.append(f"{line} {format_numbers(move, 4)}" if moved else line)
    return lines


# lines about the games model can not be read from a scene so they come from a pose that has them
def read_model_lines(path):
    actors = [[]]
    with open(path) as file:
        for line in file:
            key = line.split(" ")[0]
            if key == "actor":
                actors.append([])
            elif key in MODEL_LINES:
                actors[-1].append(line.strip())
    return actors


def get_texture_name(image):
    name = re.sub(r"\.\d{3}$", "", image.name)
    return re.sub(r"\.(png|tga|tif|jpg)$", "", name, flags=re.I)


def list_nodes(tree):
    for node in tree.nodes:
        yield node
        if node.type == "GROUP" and node.node_tree:
            yield from list_nodes(node.node_tree)


def read_slide(texture):
    links = texture.inputs["Vector"].links
    node = links[0].from_node if links else None
    if not node or node.type != "MAPPING":
        return [1, 1, 0, 0]
    x, y = node.inputs["Location"].default_value[:2]
    width, height = node.inputs["Scale"].default_value[:2]
    if not width or not height:
        return [1, 1, 0, 0]
    if node.vector_type == "TEXTURE":
        return [1 / width, 1 / height, x, y]
    return [width, height, -x / width, -y / height]


# eyes look around by sliding their textures
def read_slides(meshes):
    slides = {}
    for material in {m for mesh in meshes for m in mesh.data.materials if m and m.node_tree}:
        name = re.sub(r"\.\d{3}$", "", material.name)
        for node in list_nodes(material.node_tree):
            if node.type != "TEX_IMAGE" or not node.image:
                continue
            key, slide = (name, get_texture_name(node.image)), read_slide(node)
            if key not in slides or slide != [1, 1, 0, 0]:
                slides[key] = slide
    return slides


# a look line that names its texture is read again and one that does not stays as it was
def update_looks(lines, slides):
    looks = [line.split() for line in lines if line.startswith("look ")]
    for material, texture in sorted(slides):
        moved = slides[material, texture] != [1, 1, 0, 0]
        if moved and material not in {look[1] for look in looks}:
            print(f"{texture} on {material} is moved but has no look line")
    updated = []
    for line in lines:
        words = line.split()
        if words[0] == "look" and len(words) > 7:
            slide = slides.get((words[1], words[7]))
            if slide:
                # some scenes slide a texture a whole turn too far
                old = [float(w) for w in words[5:7]]
                slide = slide[:2] + [new + round(was - new) for new, was in zip(slide[2:], old)]
                line = f"look {words[1]} {words[2]} {format_numbers(slide, 4)} {words[7]}"
            else:
                print(f"kept the old look of {words[1]} because the scene has no {words[7]}")
        updated.append(line)
    return updated


def parse_arguments():
    arguments = sys.argv[sys.argv.index("--") + 1 :] if "--" in sys.argv else []
    parser = argparse.ArgumentParser(prog="scene_to_pose.py")
    parser.add_argument("pose", help="pose file to write")
    parser.add_argument("--like", help="pose of the same fighter to copy hidden parts and eye layers from")
    parser.add_argument("--crops", help="folder with the crop pictures")
    return parser.parse_args(arguments)


def main():
    options = parse_arguments()
    scene = bpy.context.scene
    layers = {layer.name: layer for layer in scene.view_layers}
    groups = group_by_armature(get_shown_meshes(layers.get("Render", scene.view_layers[0])))
    if not groups:
        sys.exit("no posed model in this scene")
    known = read_model_lines(options.like) if options.like else []
    for armature in list(groups)[len(known) :] if known else []:
        print(f"skipped {armature.name} because {options.like} has no model for it")
        del groups[armature]

    stock = group_by_armature(get_shown_meshes(layers["Stock"])) if "Stock" in layers else {}
    head_armature = next((a for a in stock if a in groups), next(iter(groups)))
    head = find_head(head_armature, stock.get(head_armature, []))
    camera = Camera(scene)
    body_box, head_box = measure(camera, groups, head_armature, head)
    crops = options.crops or find_crops(bpy.data.filepath)

    lines = [
        f"size {camera.width} {camera.height}",
        f"camera {format_numbers(flatten(camera.matrix, 4))} {camera.focal / camera.width:.6g}",
        f"ambient {AMBIENT}",
    ]
    lines += [write_light(o) for o in scene.objects if o.type == "LIGHT" and not o.hide_render]
    lines += [f"crop {kind.lower()} {format_numbers(read_crop(crops, kind, camera))}" for kind in ("CSP", "BP", "STC")]
    lines += [f"usual body {format_numbers(body_box, 1)}", f"usual head {format_numbers(head_box, 1)}"]

    for i, (armature, meshes) in enumerate(groups.items()):
        stiff = all(is_stiff(mesh) for mesh in meshes)
        if all(is_loose(mesh) for mesh in meshes):
            print(f"{armature.name} has no working rig so its model line has to be fixed by hand")
        placement = meshes[0].matrix_world if stiff else armature.matrix_world
        if i:
            lines.append("actor -")
        lines.append(f"model {format_numbers(flatten(placement, 4))}")
        lines.append(f"head {head.name if armature == head_armature else '-'}")
        lines += update_looks(known[i], read_slides(meshes)) if i < len(known) else []
        lines += [] if stiff else write_bones(armature)

    with open(options.pose, "w", newline="\n") as file:
        file.write("\n".join(lines) + "\n")
    print(f"wrote {options.pose}")


main()
