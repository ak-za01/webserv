import {
  ACESFilmicToneMapping,
  Box3,
  Group,
  MathUtils,
  Mesh,
  MeshBasicMaterial,
  MeshStandardMaterial,
  PerspectiveCamera,
  PlaneGeometry,
  PointLight,
  Raycaster,
  RepeatWrapping,
  Scene,
  SpotLight,
  SRGBColorSpace,
  TextureLoader,
  Vector2,
  Vector3,
  WebGLRenderer
} from "three";
import { GLTFLoader } from "./vendor/addons/loaders/GLTFLoader.js";

const MODEL_LAYOUT = {
  rack: { x: -.15, y: 0, z: -.68, height: 2.42, yaw: Math.PI / 1.6 },
  television: { x: 2.3, y: 0, z: 1.06, height: 1.37, yaw: -Math.PI / 2 - .75 },
  table: { x: 9.5, y: 0, z: 4.65, height: 1.10, yaw: -0.1 }
};

const CRT_WIDE_CAMERA = {
  position: new Vector3(0, 1.18, 6.15),
  target: new Vector3(.56, 1.13, -.30),
  fov: 40
};
const MONITOR_WIDE_SCALE = 2.50;

const RACK_GREEN = 0x18ff42;
const CONCRETE_MAPS = "/assets/Concrete012_1K-PNG/Concrete012_1K-PNG";
const FLOOR_Y = -.012;

export async function loadRoom(canvas) {
  const context = canvas.getContext("webgl2", { antialias: true, alpha: true });
  if (!context) throw new Error("WebGL 2 is unavailable");

  const models = new GLTFLoader();
  const textures = new TextureLoader();
  const [rack, television, table, monitor, map, normalMap] = await Promise.all([
    models.loadAsync("/assets/server.glb"),
    models.loadAsync("/assets/retro_crt_tv.glb"),
    models.loadAsync("/assets/office_table.glb"),
    models.loadAsync("/assets/monitor.glb"),
    textures.loadAsync(`${CONCRETE_MAPS}_Color.png`),
    textures.loadAsync(`${CONCRETE_MAPS}_NormalGL.png`)
  ]);
  map.colorSpace = SRGBColorSpace;
  return new ServerRoom(canvas, context, {
    rack: rack.scene,
    television: television.scene,
    table: table.scene,
    monitor: monitor.scene
  }, { map, normalMap });
}

// Put the model base at y = 0 before applying its scale and position.
function placeModel(model, { x, y, z, height, yaw }) {
  const pivot = new Group();
  pivot.add(model);
  pivot.rotation.y = yaw;
  const bounds = new Box3().setFromObject(pivot, true);
  const size = bounds.getSize(new Vector3());
  const center = bounds.getCenter(new Vector3());
  const scale = height / size.y;
  pivot.position.set(-center.x, -bounds.min.y, -center.z);

  const mount = new Group();
  mount.add(pivot);
  mount.scale.setScalar(scale);
  mount.position.set(x, y, z);
  return mount;
}

function furnish(scene, floorTextures, anisotropy) {
  const width = 24;
  const depth = 34;
  const tileSize = 2.5;
  for (const texture of Object.values(floorTextures)) {
    texture.wrapS = texture.wrapT = RepeatWrapping;
    texture.repeat.set(width / tileSize, depth / tileSize);
    texture.anisotropy = anisotropy;
  }
  const floor = new Mesh(new PlaneGeometry(width, depth), new MeshStandardMaterial({
    ...floorTextures,
    color: 0x696969,
    normalScale: new Vector2(.65, .65),
    roughness: .93
  }));
  floor.rotation.x = -Math.PI / 2;
  floor.position.set(0, FLOOR_Y, -2);
  scene.add(floor);
}

function addRackLights(scene, rackMesh) {
  rackMesh.updateWorldMatrix(true, false);
  const front = new Vector3(-1, 0, 0).transformDirection(rackMesh.matrixWorld);
  // Local Y coordinates of the six LED banks on the lowest row of the GLB.
  const bankCenters = [-1.35, -.81, -.27, .27, .81, 1.35];
  return bankCenters.map(across => {
    const light = new SpotLight(RACK_GREEN, 0, 2.25, .72, 1);
    rackMesh.localToWorld(light.position.set(-.5, across, .2));
    light.target.position.copy(light.position).addScaledVector(front, .56);
    light.target.position.y = FLOOR_Y;
    scene.add(light, light.target);
    return light;
  });
}

function getScreenPerimeter(geometry) {
  const edges = new Map();
  const indices = geometry.index;
  for (let i = 0; i < indices.count; i += 3) {
    const a = indices.getX(i);
    const b = indices.getX(i + 1);
    const c = indices.getX(i + 2);
    for (const [from, to] of [[a, b], [b, c], [c, a]]) {
      const key = from < to ? `${from}:${to}` : `${to}:${from}`;
      if (!edges.delete(key)) edges.set(key, [from, to]);
    }
  }

  // Shared triangle edges cancel out, leaving one loop around the screen glass.
  const next = new Map(edges.values());
  const first = next.keys().next().value;
  const perimeter = [];
  let vertex = first;
  while (next.has(vertex)) {
    perimeter.push(new Vector3().fromBufferAttribute(geometry.attributes.position, vertex));
    const following = next.get(vertex);
    next.delete(vertex);
    vertex = following;
  }
  if (vertex !== first || perimeter.length < 4 || next.size) {
    throw new Error("The CRT screen needs a single closed perimeter");
  }
  return perimeter;
}

function displayTransform([topLeft, topRight, bottomRight, bottomLeft], width, height) {
  // A projective transform maps the iframe's four corners to the screen corners.
  const rightEdge = topRight.clone().sub(bottomRight);
  const bottomEdge = bottomLeft.clone().sub(bottomRight);
  const offset = topLeft.clone().sub(topRight).add(bottomRight).sub(bottomLeft);
  const divisor = rightEdge.cross(bottomEdge);
  if (Math.abs(divisor) < 1e-6) return null;
  const horizontalPerspective = offset.cross(bottomEdge) / divisor;
  const verticalPerspective = rightEdge.cross(offset) / divisor;
  const horizontal = topRight.clone().multiplyScalar(1 + horizontalPerspective).sub(topLeft);
  const vertical = bottomLeft.clone().multiplyScalar(1 + verticalPerspective).sub(topLeft);

  return `matrix3d(${[
    horizontal.x / width, horizontal.y / width, 0, horizontalPerspective / width,
    vertical.x / height, vertical.y / height, 0, verticalPerspective / height,
    0, 0, 1, 0,
    topLeft.x, topLeft.y, 0, 1
  ].join(",")})`;
}

function roundedScreenPath(points) {
  const coordinates = point => `${point.x.toFixed(2)} ${point.y.toFixed(2)}`;
  const start = points[0].clone().lerp(points[points.length - 1], .5);
  const curves = points.map((point, index) => {
    const midpoint = point.clone().lerp(points[(index + 1) % points.length], .5);
    return `Q ${coordinates(point)} ${coordinates(midpoint)}`;
  });
  return `path("M ${coordinates(start)} ${curves.join(" ")} Z")`;
}

function openDisplay(mesh) {
  mesh.geometry.computeBoundingBox();
  // Leave an opening for the page while the mesh still hides the case behind it.
  mesh.material = new MeshBasicMaterial({ colorWrite: false });
  mesh.renderOrder = -1;
  return mesh.geometry.boundingBox;
}

function makeCrtDisplay(television) {
  const glass = television.getObjectByName("Object_9");
  glass.material.depthWrite = false;
  glass.material.forceSinglePass = true;
  glass.material.clearcoatRoughness = .23;
  glass.material.opacity *= .68;

  const mesh = television.getObjectByName("Object_7");
  const bounds = openDisplay(mesh);
  const size = bounds.getSize(new Vector3());
  const center = bounds.getCenter(new Vector3());
  center.x = bounds.min.x + size.x * .7;
  const target = mesh.localToWorld(center);
  const front = new Vector3(1, 0, 0).transformDirection(mesh.matrixWorld);

  const edge = getScreenPerimeter(mesh.geometry);
  const perimeter = edge.map(point => mesh.localToWorld(point.clone()));
  // Local Y runs up the glass and local Z runs toward its left edge.
  const corners = [[1, 1], [1, -1], [-1, -1], [-1, 1]].map(([y, z]) => {
    const corner = edge.reduce((best, point) =>
      (point.y - best.y) * y + (point.z - best.z) * z > 0 ? point : best);
    return mesh.localToWorld(corner.clone());
  });
  const scale = mesh.getWorldScale(new Vector3());
  return {
    mesh, target, front, corners, perimeter,
    position: new Vector3(),
    halfWidth: size.z * scale.z * .47,
    halfHeight: size.y * scale.y * .467,
    verticalFit: .8,
    crtLight: 2
  };
}

function makeMonitorDisplay(monitor) {
  const casing = monitor.getObjectByName("Cube_Case_0").material;
  casing.color.setHex(0x242a31);
  casing.roughness = .72;

  const mesh = monitor.getObjectByName("Cube_RenderMonitor_0");
  const { min, max } = openDisplay(mesh);
  // The monitor face lies in its local X/Z plane and points along negative Y.
  const corners = [[min.x, max.z], [max.x, max.z], [max.x, min.z], [min.x, min.z]]
    .map(([x, z]) => mesh.localToWorld(new Vector3(x, min.y, z)));
  return {
    mesh,
    target: corners[0].clone().lerp(corners[2], .5),
    front: new Vector3(0, -1, 0).transformDirection(mesh.matrixWorld),
    corners,
    position: new Vector3(),
    halfWidth: corners[0].distanceTo(corners[1]) / 2,
    halfHeight: corners[0].distanceTo(corners[3]) / 2,
    verticalFit: .61,
    crtLight: 5.4
  };
}

class ServerRoom {
  constructor(canvas, context, models, floorTextures) {
    this.canvas = canvas;
    this.renderer = new WebGLRenderer({ canvas, context });
    this.renderer.setPixelRatio(1);
    this.renderer.toneMapping = ACESFilmicToneMapping;
    this.camera = new PerspectiveCamera(CRT_WIDE_CAMERA.fov, 1, .04, 48);
    this.scene = new Scene();
    furnish(this.scene, floorTextures, Math.min(4, this.renderer.capabilities.getMaxAnisotropy()));

    const rack = placeModel(models.rack, MODEL_LAYOUT.rack);
    const television = placeModel(models.television, MODEL_LAYOUT.television);
    const table = placeModel(models.table, MODEL_LAYOUT.table);
    // Write depth for the table surfaces and keep the bolt decal cutouts.
    table.traverse(object => {
      if (!object.isMesh) return;
      object.material.transparent = false;
      object.material.depthWrite = true;
      object.material.alphaTest = .5;
    });
    const tabletop = new Box3().setFromObject(table, true).max.y;
    const desk = new Group();
    desk.position.copy(table.position);
    desk.position.y = tabletop;
    desk.rotation.y = MODEL_LAYOUT.table.yaw;
    const monitorModel = placeModel(models.monitor, { x: 0, y: 0, z: -.18, height: 1.03, yaw: 0 });
    desk.add(monitorModel);
    this.scene.add(rack, television, table, desk);

    const rackMesh = rack.getObjectByName("Server_Body_Placeable_0");
    this.rackMaterial = rackMesh.material;
    this.rackMaterial.emissive.setHex(RACK_GREEN);
    this.rackMaterial.toneMapped = false;
    // The LED pixels keep their emitted color while the housing reflects the CRT.
    this.rackMaterial.onBeforeCompile = shader => {
      shader.fragmentShader = shader.fragmentShader.replace("#include <opaque_fragment>", `
        #ifdef USE_EMISSIVEMAP
          outgoingLight = mix(outgoingLight, totalEmissiveRadiance, emissiveColor.r);
        #endif
        #include <opaque_fragment>
      `);
    };
    this.rackLights = addRackLights(this.scene, rackMesh);
    const crt = makeCrtDisplay(television);
    const monitor = makeMonitorDisplay(monitorModel);
    this.displays = { crt, monitor };
    this.wideViews = {
      crt: { position: new Vector3(), target: CRT_WIDE_CAMERA.target, crtLight: 5.4 },
      monitor: { position: new Vector3(), target: monitor.target, crtLight: monitor.crtLight }
    };

    this.screenLight = new PointLight(0xc5d7ff, this.wideViews.crt.crtLight, 3.8);
    this.screenLight.position.copy(crt.target).addScaledVector(crt.front, .70);
    const deskLight = new PointLight(0xdbe7ff, 4.8, 4.2);
    deskLight.position.copy(monitor.target).addScaledVector(monitor.front, 1.02);
    deskLight.position.y += .42;
    this.scene.add(this.screenLight, deskLight);

    this.setRackPower(0);
    this.currentTarget = new Vector3();
    this.moveOrigin = { position: new Vector3(), target: new Vector3(), crtLight: 5.4, clearance: 0 };
    this.raycaster = new Raycaster();
    this.pointer = new Vector2();
  }

  setRackPower(power) {
    this.rackMaterial.emissiveIntensity = power;
    for (const light of this.rackLights) light.intensity = power * 2.3;
  }

  resize(width, height) {
    this.width = width;
    this.height = height;
    this.renderer.setSize(width, height, false);
    const aspect = width / height;
    this.camera.aspect = aspect;
    this.camera.updateProjectionMatrix();

    const tangent = Math.tan(this.camera.fov * Math.PI / 360);
    for (const [name, display] of Object.entries(this.displays)) {
      const verticalFit = Math.min(display.verticalFit, 1 - 114 / height);
      const distance = Math.max(
        display.halfWidth / (tangent * aspect * .89),
        display.halfHeight / (tangent * verticalFit)
      );
      display.position.copy(display.target).addScaledVector(display.front, distance);
      let pixelsPerUnit = height / (tangent * distance);
      if (name === "monitor") pixelsPerUnit = Math.max(pixelsPerUnit, 320 / display.halfWidth);
      display.width = Math.round(display.halfWidth * pixelsPerUnit);
      display.height = Math.round(display.halfHeight * pixelsPerUnit);
    }

    const crtFit = Math.max(1, 1.35 / aspect);
    this.wideViews.crt.position.copy(CRT_WIDE_CAMERA.position).sub(CRT_WIDE_CAMERA.target)
      .multiplyScalar(crtFit).add(CRT_WIDE_CAMERA.target);

    const { monitor } = this.displays;
    this.wideViews.monitor.position.copy(monitor.position).sub(monitor.target)
      .multiplyScalar(MONITOR_WIDE_SCALE).add(monitor.target);
  }

  getView({ screen, wide }) {
    return wide ? this.wideViews[screen] : this.displays[screen];
  }

  startMove(destination) {
    const view = this.getView(destination);
    this.moveOrigin.position.copy(this.camera.position);
    this.moveOrigin.target.copy(this.currentTarget);
    this.moveOrigin.crtLight = this.screenLight.intensity;
    const travel = Math.abs(view.position.x - this.camera.position.x);
    this.moveOrigin.clearance = MathUtils.clamp((travel - 2) * .4, 0, 2.2);
  }

  draw(destination, progress) {
    const view = this.getView(destination);
    this.camera.position.lerpVectors(this.moveOrigin.position, view.position, progress);
    // Leave clearance for pans across the room.
    this.camera.position.z += this.moveOrigin.clearance * Math.sin(Math.PI * progress);
    this.currentTarget.lerpVectors(this.moveOrigin.target, view.target, progress);
    this.camera.lookAt(this.currentTarget);

    this.screenLight.intensity = MathUtils.lerp(this.moveOrigin.crtLight, view.crtLight, progress);
    this.renderer.render(this.scene, this.camera);
  }

  hitsDisplay(event, name) {
    const rect = this.canvas.getBoundingClientRect();
    this.pointer.set(
      (event.clientX - rect.left) / rect.width * 2 - 1,
      1 - (event.clientY - rect.top) / rect.height * 2
    );
    this.raycaster.setFromCamera(this.pointer, this.camera);
    return this.raycaster.intersectObject(this.displays[name].mesh, false).length > 0;
  }

  getDisplayProjection(name) {
    const { target, front, corners, perimeter, width, height } = this.displays[name];
    if (this.camera.position.clone().sub(target).dot(front) <= 0) return null;

    const projected = corners.map(point => point.clone().project(this.camera));
    if (projected.some(point => point.z <= -1 || point.z >= 1)) return null;
    if (["x", "y"].some(axis => projected.every(point => point[axis] < -1) ||
      projected.every(point => point[axis] > 1))) return null;

    const pixel = point => new Vector2((1 + point.x) * this.width / 2, (1 - point.y) * this.height / 2);
    const center = pixel(target.clone().project(this.camera));
    const pixels = projected.map(pixel);
    const frame = perimeter ? pixels.map(point => point.lerp(center, -.012)) : pixels;
    const transform = displayTransform(frame, width, height);
    if (!transform) return null;

    const clipPath = perimeter
      ? roundedScreenPath(perimeter.map(point => pixel(point.clone().project(this.camera)).lerp(center, .022)))
      : `polygon(${frame.map(point => `${point.x}px ${point.y}px`).join(",")})`;
    return { transform, clipPath, width, height };
  }
}
