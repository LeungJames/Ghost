"""Build and verify a Gothic stonework kit in Blender 5.3. Units are metres.

Run from Blender with runpy.run_path(..., run_name="__main__") or in background
with blender -b --python build_eclipse.py. The active scene is never exported.
"""

import math
from math import cos, sin, pi, tau
from pathlib import Path
from random import Random

import bpy
import bmesh
from mathutils import Vector


PROJECT = Path(__file__).resolve().parents[3]
OUTPUT = PROJECT / "SourceArt" / "Eclipse"
STONE, TRIM, GOLD, GLOW = range(4)
PALETTE = [
    ("Stone", (.085, .092, .12), .0, .83),
    ("Trim", (.34, .32, .30), .08, .61),
    ("Gold", (.56, .29, .085), .82, .31),
    ("Glow", (1., .32, .064), .2, .25),
]


def palette():
    for name, rgb, metal, rough in PALETTE:
        mat = bpy.data.materials.new(name)
        mat.diffuse_color = (*rgb, 1.)
        mat.metallic = metal
        mat.roughness = rough
        mat.use_nodes = True
        shader = next(node for node in mat.node_tree.nodes if node.type == 'BSDF_PRINCIPLED')
        shader.inputs["Base Color"].default_value = mat.diffuse_color
        shader.inputs["Metallic"].default_value = metal
        shader.inputs["Roughness"].default_value = rough
        if name == "Glow":
            shader.inputs["Emission Color"].default_value = (*rgb, 1.)
            shader.inputs["Emission Strength"].default_value = 3.5
        yield mat


def point(angle, radius, x=0., z=0.):
    return x + radius * cos(angle), z + radius * sin(angle)


def circle(radius, count, x=0., z=0., a=0., b=tau):
    return [point(a + (b - a) * i / count, radius, x, z) for i in range(count + 1)]


class Carving:
    def __init__(self):
        self.vertices = []
        self.faces = []
        self.colors = []

    def face(self, indices, color):
        self.faces.append(indices)
        self.colors.append(color)

    def loft(self, sections, color, closed=False, top=None):
        # Each profile is a loop, and adjacent loops share their edges.
        n, m, base = len(sections), len(sections[0]), len(self.vertices)
        for loop in sections:
            self.vertices.extend(loop)
        for i in range(n if closed else n - 1):
            for j in range(m):
                a = base + i * m
                b = base + ((i + 1) % n) * m
                k = (j + 1) % m
                self.face((a + j, a + k, b + k, b + j), color)
        if not closed:
            self.face(tuple(reversed(range(base, base + m))), color)
            self.face(tuple(range(base + (n - 1) * m, base + n * m)), color if top is None else top)

    def plate(self, shape, depth, color, y=0.):
        self.loft([[(x, side, z) for x, z in shape]
                   for side in (y - depth / 2, y + depth / 2)], color)

    def ribbon(self, points, width, depth, color, y=0., closed=False):
        path = [Vector(p) for p in points]
        if closed and (path[0] - path[-1]).length < .00001:
            path.pop()
        loops = []
        for i, p in enumerate(path):
            left = (p - path[i-1]).normalized()
            right = (path[(i+1) % len(path)] - p).normalized()
            if not closed:
                if i == 0:
                    left = right
                if i == len(path)-1:
                    right = left
            tangent = (left + right).normalized()
            delta = Vector((-tangent.y, tangent.x)) * (.5 * width / max(.48, tangent.dot(left)))
            a, b = p - delta, p + delta
            loops.append([(a.x, y-depth/2, a.y), (b.x, y-depth/2, b.y),
                          (b.x, y+depth/2, b.y), (a.x, y+depth/2, a.y)])
        self.loft(loops, color, closed)

    def ring(self, r, w, d, color, x=0., z=0., n=64, y=0.):
        self.ribbon(circle(r, n, x, z), w, d, color, y, True)

    def jewel(self, x, z, radius, depth, color, n=8):
        self.plate(circle(radius, n, x, z)[:-1], depth, color)

    def turn(self, x, y, profile, n, color, rotation=0.):
        loops = []
        for height, radius in profile:
            loops.append([(x + radius * cos(rotation + tau*i/n),
                           y + radius * sin(rotation + tau*i/n), height) for i in range(n)])
        self.loft(loops, color)

    def fleur(self, x, z, scale, depth):
        # A split leaf with two curling side petals.
        for sign in [-1, 1]:
            leaf = [(.02, .02), (.09, .50), (.26, .71), (.47, .68), (.55, .40),
                    (.38, .49), (.24, .40), (.18, .08)]
            self.plate([(x+sign*scale*u, z+scale*v) for u, v in leaf], depth, GOLD)
        self.plate([(x+scale*u, z+scale*v) for u, v in
                    [(0,-.19),(.11,.21),(.05,.52),(.13,.81),(0,1.31),(-.13,.81),
                     (-.05,.52),(-.11,.21)]], depth+.025, TRIM)
        self.jewel(x, z+.13*scale, .125*scale, depth+.064, GLOW, 4)

    def eclipse(self, r, depth):
        # A broken sun with a second, eccentric arc and a vertical spear.
        for sign in [-1, 1]:
            a = pi * (.5 if sign == 1 else 1.5)
            self.ribbon(circle(r, 36, a=a+.18, b=a+pi-.18), r*.098, depth, GOLD)
            self.ribbon(circle(r*.82, 28, a=a+.28, b=a+pi-.31), r*.036, depth+.01, GLOW)
        self.plate([(r*u, r*v) for u, v in [(0,1.5),(.13,.17),(.29,0),(.13,-.17),
                      (0,-1.53),(-.13,-.17),(-.29,0),(-.13,.17)]], depth+.025, GOLD)
        self.plate([(0,.64*r),(.089*r,0),(0,-.64*r),(-.089*r,0)], depth+.05, GLOW)


def rose(c):
    for i in range(36):
        a, b = tau*i/36+.002, tau*(i+1)/36-.002
        c.ribbon(circle(5.215, 4, a=a, b=b), .553, .54, STONE if i%3 else TRIM)
    for r, w, d, m in [(5.41,.167,.68,TRIM),(5.27,.058,.71,GOLD),(5.04,.12,.69,TRIM),
                        (4.93,.085,.49,GOLD),(4.84,.033,.47,GLOW),(4.68,.14,.38,STONE),
                        (2.13,.19,.49,TRIM),(2.12,.04,.54,GOLD),(1.99,.047,.39,GLOW),
                        (1.14,.12,.44,STONE),(1.11,.047,.52,GOLD)]:
        c.ring(r,w,d,m,n=144 if r > 3 else 72)
    for i in range(12):
        a = tau*i/12
        def spoke(u, v):
            return (u*cos(a)-v*sin(a), u*sin(a)+v*cos(a))
        # A pointed lancet crowns each radial mullion. The ribs straddle
        # real open space, including a small cusp in either shoulder.
        for sign in (-1,1):
            shape = [(2.135,0),(2.43,.365),(2.77,.56),(3.14,.62),(3.5,.59),
                     (3.86,.485),(4.2,.31),(4.72,0)]
            path = [spoke(u,sign*v) for u,v in shape]
            c.ribbon(path,.151,.372,TRIM)
            c.ribbon(path,.042,.441,GOLD)
            path = [spoke(u,sign*v) for u,v in [(2.76,.55),(3.02,.32),(3.25,.27),(3.51,.36),(3.62,.55)]]
            c.ribbon(path,.081,.267,STONE)
        x,z = spoke(3.97,0)
        c.ring(.29,.058,.25,GOLD,x,z,20)
        x,z = spoke(1.596,0)
        c.ring(.404,.103,.32,TRIM,x,z,24)
        c.ring(.343,.031,.357,GOLD,x,z,24)
        x,z = spoke(5.21,0)
        c.jewel(x,z,.157,.77,GOLD)
        c.jewel(x,z,.084,.81,GLOW,6)
        b = a + pi/12
        bar = [point(b,2.10),point(b,4.88)]
        c.ribbon(bar,.142,.314,STONE)
        c.ribbon(bar,.039,.361,GOLD)
        x,z = point(b,3.916)
        c.ring(.462,.082,.28,TRIM,x,z,28)
        for j in range(3):
            u,v = point(b+j*tau/3,.193,x,z)
            c.ring(.178,.051,.207,GOLD,u,v,13)
        x,z = point(b,4.86)
        c.jewel(x,z,.113,.52,GLOW,4)
    c.eclipse(.81,.47)


def pier(c, x, spring, width=1., broken=False):
    # Bundled shafts on an octagonal plinth. Bands and fillets follow the
    # individual shafts through the lower courses.
    def lathe(profile, m, n=12):
        c.turn(x, 0, [(h, r*width) for h,r in profile], n,m,pi/n)
    lathe([(0,1),(.22,1),(.34,.87),(.43,.86)],STONE,8)
    lathe([(.34,.94),(.43,.94),(.53,.80),(.57,.80)],TRIM,8)
    lathe([(.55,.82),(.79,.79),(.91,.69)],STONE)
    lathe([(.56,.824),(.61,.824)],GOLD)
    top = spring if broken else spring-.60
    if not broken:
        lathe([(.84,.62),(top,.62)],STONE)
    else:
        rng = Random(661)
        low, high = [], []
        for i in range(20):
            a = tau*i/20
            h = top-.76+.43*cos(a)+rng.uniform(-.27,.27)
            u,v = point(a,.586*width,x,0)
            low.append((u,v,.81))
            high.append((u,v,h))
        c.loft([low,high],STONE,top=TRIM)
    for j in range(12):
        a = tau*j/12
        u,v = point(a,.585*width,x,0)
        end = top if not broken else top-.89+.51*cos(a)+.254*sin(5*a)
        r = (.143 if j%3==0 else .111)*width
        c.turn(u,v,[(.81,r*1.18),(1.06,r*1.18),(1.17,r),(end-.16,r),(end,r*1.08)],
               8, TRIM if j%3==0 else STONE)
        if j%3 == 0:
            u,v = point(a,.732*width,x,0)
            c.turn(u,v,[(1.18,.022*width),(end-.2,.022*width)],6,GOLD)
    for z in [1.1,top-.18 if not broken else 4.58]:
        lathe([(z-.13,.76),(z-.07,.78),(z+.08,.78),(z+.16,.72)],TRIM)
        lathe([(z-.03,.793),(z+.044,.793)],GOLD)
    if broken:
        for z in (2.28,3.94):
            lathe([(z-.062,.75),(z+.062,.75)],GOLD)
        for j in range(8):
            a = tau*j/8
            u,v = point(a,.802*width,x)
            c.turn(u,v,[(2.29,.03),(3.1,.104),(3.94,.03)],6,GOLD)
            c.turn(u,v,[(2.94,.052),(3.1,.123),(3.28,.052)],6,GLOW)
        c.fleur(x,2.51,.88,width*1.59)
        lathe([(5.04,.76),(5.19,.76),(5.31,.69)],STONE)
        lathe([(5.09,.768),(5.134,.768)],GOLD)
    else:
        lathe([(top-.07,.728),(top+.18,.82),(top+.29,.87),(spring-.13,.878)],STONE)
        lathe([(spring-.24,.87),(spring-.105,.99),(spring,.99)],TRIM,8)
        lathe([(spring-.18,.96),(spring-.126,.999)],GOLD,8)
        c.fleur(x,top-.045,.42,width*1.83)


def archway(c,x,s,half,thickness,broken=False):
    # Two circular arcs meet in a pointed vault. Offset their radii while
    # solving for the crown on the symmetry plane, keeping mouldings continuous.
    for side in (-1,1):
        def arc(offset,lo=0.,hi=1.,n=21):
            radius = half*2 + offset
            angle = math.acos(half/radius)
            return [(x+side*(radius*cos(angle*(lo+(hi-lo)*i/n))-half),
                      s+radius*sin(angle*(lo+(hi-lo)*i/n))) for i in range(n+1)]
        end = (6 if side==-1 else 2) if broken else 12
        for i in range(end):
            lo = (i+.016)/12
            hi = (i+.984)/12
            stone = arc(0,lo,hi,3) + arc(thickness,lo,hi,3)[::-1]
            c.plate(stone,1.16 if i%3 else 1.25,STONE)
        for k,w,d,m in [(0,.106,1.26,TRIM),(.105,.029,1.31,GLOW),(.18,.108,1.34,TRIM),
                        (.309,.042,1.39,GOLD),(.732,.046,1.39,GOLD),(.85,.096,1.33,TRIM),
                        (.99,.127,1.306,TRIM)]:
            end_frac = end/12 if not broken else (end-.12-(k*1.9)%1)/12
            c.ribbon(arc(k*thickness,0,end_frac),w,d,m)
        for i in range(1,end,2):
            u,v = arc(.49*thickness,i/12,i/12,1)[0]
            c.jewel(u,v,.13,1.32,GOLD)
            c.jewel(u,v,.065,1.4,GLOW,4)
    if not broken:
        z = s+math.sqrt(3)*half
        c.plate([(x-.37,z+.82),(x-.206,z-.13),(x,z-.41),(x+.206,z-.13),(x+.37,z+.82)],1.47,STONE)
        c.fleur(x,z-.13,.816,1.51)


def arch(c):
    for x in (-4.145,4.145):
        pier(c,x,6.68,.907)
        c.turn(x,0,[(6.67,.66),(7.51,.61),(7.74,.52),(9.06,.47),(9.23,.58)],8,STONE)
        c.turn(x,0,[(9.17,.61),(9.33,.61),(9.49,.45)],8,TRIM)
        c.turn(x,0,[(9.45,.46),(11.82,.029)],8,STONE)
        c.turn(x,0,[(10.2,.365),(10.31,.365)],8,GOLD)
        c.fleur(x,7.76,.99,1.14)
        for offset in (-.5,.5):
            c.turn(x+offset,0,[(6.68,.168),(8.13,.16),(8.84,.012)],6,TRIM)
    archway(c,0,6.68,3.5,1.17)


def gallery(c):
    for x in (-11.24,-3.747,3.747,11.24):
        pier(c,x,4.77,.78)
    for i in (-1,0,1):
        archway(c,i*7.493,4.77,3.14,1.05,broken=i==1)
    for x in (-11.24,-3.747,3.747):
        c.turn(x,0,[(4.76,.54),(6.9,.52),(7.21,.56),(7.38,.43)],8,STONE)
        c.turn(x,0,[(7.38,.49),(7.47,.49),(8.97,.035)],8,TRIM)
        c.turn(x,0,[(7.261,.542),(7.325,.542)],8,GOLD)
        c.fleur(x,5.64,.71,1.09)


def shards(c):
    rng = Random(113)
    for i in range(27):
        a = i*2.39996
        scale = 1. if i == 0 else rng.uniform(.31,.62) if i < 6 else rng.uniform(.05,.20)
        x = (1.7-.65*scale)*cos(a) if i else 0
        y = (1.23-.45*scale)*sin(a)
        z = rng.uniform(-1.84,1.96) if i else .22
        profiles = []
        n = rng.randrange(4,8)
        angles = [tau*j/n + rng.uniform(-.19,.19) for j in range(n)]
        lean = rng.uniform(-.57,.57)
        for h, radius in [(-1.59,.17),(-.44,.60),(.45,.74),(.94,.39)]:
            loop = []
            for angle in angles:
                r = scale * radius * rng.uniform(.73,1.19)
                loop.append((x+r*cos(angle)+h*scale*lean, y+r*sin(angle),
                             z+(h+rng.uniform(-.16,.16))*scale))
            profiles.append(loop)
        c.loft(profiles, STONE if i%4!=2 else TRIM, top=TRIM)
        if i < 6:
            # A broken, gilded seam climbing one stone face.
            for j in (0,n//2):
                p,q,t = [Vector(profiles[k][j]) for k in range(3)]
                for v,w in ((p,q),(q,t)):
                    direction = (w-v).normalized()
                    right = direction.orthogonal().normalized()
                    up = direction.cross(right)
                    rings = []
                    for center,mult in ((v,.74),((v+w)*.5,1.32),(w,.85)):
                        rings.append([tuple(center + (right*cos(k*pi/3)+up*sin(k*pi/3))*.037*scale*mult)
                                      for k in range(6)])
                    c.loft(rings, GOLD if i%2 else GLOW)


def seal(c):
    # The annulus has no backing plane. Its gaps expose the level material.
    for r,w,d,m in [(6.944,.096,.012,STONE),(6.855,.044,.016,GOLD),(6.78,.022,.019,GLOW),
                    (6.22,.05,.013,TRIM),(6.13,.092,.011,STONE),(6.115,.021,.02,GOLD),
                    (5.74,.064,.012,GOLD),(3.43,.047,.015,GOLD),(3.31,.025,.019,GLOW),
                    (2.28,.115,.014,STONE),(2.26,.026,.019,GOLD)]:
        c.ring(r,w,d,m,n=192)
    for i in range(24):
        a = tau*i/24
        def glyph(shape):
            return [(u*cos(a)-v*sin(a),u*sin(a)+v*cos(a)) for u,v in shape]
        c.ribbon(circle(5.88,8,a=a+.02,b=a+pi/12-.02),.088,.01,TRIM)
        c.plate(glyph([(6.23,0),(6.52,-.115),(6.75,0),(6.52,.115)]),.017,GOLD)
        c.plate(glyph([(6.39,0),(6.52,-.051),(6.66,0),(6.52,.051)]),.021,GLOW)
        for j in range(1,6):
            b = a+j*tau/144
            c.ribbon([point(b,6.54 if j!=3 else 6.33),point(b,6.74)],.038,.013,TRIM)
        if i%2:
            c.plate(glyph([(3.44,0),(4.21,-.238),(5.59,0),(4.21,.238)]),.011,STONE)
            c.plate(glyph([(3.62,0),(4.21,-.123),(5.22,0),(4.21,.123)]),.017,GOLD)
        else:
            for sign in [-1,1]:
                path = glyph([(2.35,0),(3.64,.54*sign),(4.17,.59*sign),
                              (4.84,.40*sign),(5.81,0)])
                c.ribbon(path,.087,.013,TRIM)
                c.ribbon(path,.024,.018,GOLD)
            c.plate(glyph([(3.44,0),(4.67,-.143),(5.68,0),(4.67,.143)]),.016,GOLD)
            c.plate(glyph([(4.15,0),(4.67,-.061),(5.25,0),(4.67,.061)]),.02,GLOW)
            u,v = point(a+pi/12,2.74)
            c.ring(.287,.042,.016,GOLD,u,v,18)
            c.jewel(u,v,.087,.019,GLOW,4)
    main = len(c.vertices)
    c.eclipse(1.41,.015)
    # Bring the signature spear into the same narrow relief as the paving.
    c.vertices = [(x,z,.012+(.5 if i<main else .175)*y) for i,(x,y,z) in enumerate(c.vertices)]


def mesh_object(label, draw, collection, materials):
    c = Carving()
    draw(c)
    mesh = bpy.data.meshes.new("SM_Eclipse"+label)
    mesh.from_pydata(c.vertices,[],c.faces)
    for mat in materials:
        mesh.materials.append(mat)
    mesh.polygons.foreach_set("material_index",c.colors)
    mesh.update()
    bm = bmesh.new()
    bm.from_mesh(mesh)
    bmesh.ops.recalc_face_normals(bm,faces=list(bm.faces))
    if label != "Seal":
        edges = [e for e in bm.edges if e.calc_length()>.074 and e.calc_face_angle(0.)>.56
                 and all(f.material_index in (STONE,TRIM) for f in e.link_faces)]
        bmesh.ops.bevel(bm,geom=edges,offset=.013,segments=1,affect='EDGES',clamp_overlap=True)
        bmesh.ops.dissolve_degenerate(bm,edges=list(bm.edges),dist=.00005)
    bmesh.ops.triangulate(bm,faces=list(bm.faces),quad_method='BEAUTY',ngon_method='BEAUTY')
    bmesh.ops.recalc_face_normals(bm,faces=list(bm.faces))
    bm.normal_update()
    # World-sized box projection gives the stone a consistent texel density.
    uv = bm.loops.layers.uv.new("UVMap")
    for f in bm.faces:
        axis = max(range(3),key=lambda i:abs(f.normal[i]))
        for loop in f.loops:
            v = loop.vert.co
            loop[uv].uv = (v[1 if axis==0 else 0]/2, v[1 if axis==2 else 2]/2)
    bm.to_mesh(mesh)
    bm.free()
    mesh.update()
    if mesh.validate():
        raise ValueError(label+" mesh required unexpected topology repairs")
    if set(p.material_index for p in mesh.polygons) != set(range(4)):
        raise ValueError(label+" is missing a material")
    obj = bpy.data.objects.new(mesh.name,mesh)
    collection.objects.link(obj)
    return obj


def export(obj,scene):
    file = OUTPUT/(obj.name+".fbx")
    layer = scene.view_layers[0]
    layer.update()
    with bpy.context.temp_override(scene=scene,view_layer=layer,selected_objects=[obj],
                                   active_object=obj,object=obj):
        result = bpy.ops.export_scene.fbx(
            filepath=str(file),check_existing=False,use_selection=True,object_types={'MESH'},
            apply_unit_scale=True,apply_scale_options='FBX_SCALE_NONE',
            axis_forward='Y',axis_up='Z',bake_space_transform=True,
            mesh_smooth_type='FACE',bake_anim=False,add_leaf_bones=False,
            path_mode='STRIP',use_custom_props=False)
    if result != {'FINISHED'} or file.stat().st_size < 10000:
        raise RuntimeError("FBX export failed for "+obj.name)
    verify(obj,file)
    print(obj.name,len(obj.data.polygons),"tris",tuple(round(d,3) for d in obj.dimensions),file.stat().st_size)


def verify(obj,file):
    from io_scene_fbx import parse_fbx

    def child(element,key):
        return next(n for n in element.elems if n.id==key)
    data,_ = parse_fbx.parse(str(file))
    models = child(data,b"Objects")
    meshes = [n for n in models.elems if n.id==b"Geometry"]
    assert len(meshes)==1
    slots = [m.props[1].split(b'\x00')[0].decode() for m in models.elems if m.id==b'Material']
    assert slots==[mat.name for mat in obj.data.materials]
    mesh = meshes[0]
    vertices = child(mesh,b"Vertices").props[0]
    for i in range(3):
        span = max(vertices[i::3])-min(vertices[i::3])
        assert abs(span-obj.dimensions[i]*100)<.001, (obj.name,i,span)
    indices = child(mesh,b"PolygonVertexIndex").props[0]
    assert len(indices)==3*len(obj.data.polygons)
    assert len(child(child(mesh,b"LayerElementUV"),b"UVIndex").props[0])==len(indices)


def generate():
    OUTPUT.mkdir(parents=True, exist_ok=True)
    scene = bpy.data.scenes.new("Eclipse Architecture")
    scene.unit_settings.system = 'METRIC'
    scene.unit_settings.scale_length = 1.
    collection = bpy.data.collections.new("Eclipse • Cathedral fragments")
    scene.collection.children.link(collection)
    materials = []
    objects = []
    try:
        materials.extend(palette())
        for label,draw in [("Rose",rose),("Arch",arch),("Pillar",lambda c:pier(c,0,7.12,1.15,True)),
                           ("Gallery",gallery),("Shards",shards),("Seal",seal)]:
            obj = mesh_object(label,draw,collection,materials)
            objects.append(obj)
            export(obj,scene)
        # Save only this kit, with pieces separated in a showroom arrangement.
        for obj, offset in zip(objects,[(0,5,6),(-12,5,0),(11,6,0),(0,16,0),(9,0,3),(0,-5,0)]):
            obj.location = offset
        scene.view_layers[0].update()
        bpy.data.libraries.write(str(OUTPUT/"Eclipse.blend"),{scene},fake_user=True,compress=True)
    finally:
        # Only the newly created scene and its own resources are released.
        owned = [scene,collection,*objects,*[obj.data for obj in objects],*materials]
        bpy.data.batch_remove(ids=owned)


if __name__ == "__main__":
    generate()
