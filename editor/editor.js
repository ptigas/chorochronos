// Chorochronos layout editor: build a loudspeaker layout in 3D and export it as the JSON the Room reads.
// Layout coordinates: metres, x = right, y = towards the stage, z = height. three.js: X = x, Y = z, Z = -y.
import * as THREE from 'three';
import { OrbitControls } from 'three/addons/controls/OrbitControls.js';
import { TransformControls } from 'three/addons/controls/TransformControls.js';
import { CSS2DRenderer, CSS2DObject } from 'three/addons/renderers/CSS2DRenderer.js';

const COL = { bg: 0x0b0b0a, fg: 0xede8dc, dim: 0x7d776b, faint: 0x2a2824, acc: 0xe0140c, body: 0x16110f };
const STORE = 'chorochronos.layoutEditor.v1';
const $ = (id) => document.getElementById(id);
const r2 = (v) => Math.round(v * 100) / 100;

// ------------------------------------------------------------------ layout model
let L = null;             // the layout being edited (plugin JSON format)
let sel = -1;             // selected speaker index
let snap = false;
const undoStack = [], redoStack = [];

const FALLBACK = {
  name: 'New layout', scale: 1, ear_height: 1.2,
  room: { x_min: -6, x_max: 6, y_min: -5, y_max: 5, ceiling: 4, rt60: 1.0 },
  speakers: Array.from({ length: 8 }, (_, i) => {
    const a = (22.5 + 45 * i) * Math.PI / 180;
    return { ch: i + 1, x: r2(4 * Math.sin(a)), y: r2(4 * Math.cos(a)), z: 1.8, model: '' };
  }),
  seats: { centre: { x: 0, y: 0, yaw: 0 } },
};

function normalise(src) {
  const o = JSON.parse(JSON.stringify(src));
  if (!Array.isArray(o.speakers) || o.speakers.length === 0) throw new Error('no "speakers" array');
  const s = Number(o.scale ?? 1) || 1;
  o.speakers = o.speakers.map((k, i) => ({ ...k, ...(k.yaw != null ? { yaw: Number(k.yaw) } : {}), ...(k.pitch != null ? { pitch: Number(k.pitch) } : {}), ch: Number(k.ch ?? i + 1), x: r2(Number(k.x ?? 0) * s), y: r2(Number(k.y ?? 0) * s), z: r2(Number(k.z ?? 1.8)), model: k.model ?? '' }));
  o.room = { ...(o.room || {}) };
  for (const key of ['x_min', 'x_max', 'y_min', 'y_max']) if (o.room[key] != null) o.room[key] = r2(Number(o.room[key]) * s);
  const xs = o.speakers.map(k => k.x), ys = o.speakers.map(k => k.y);
  o.room.x_min ??= r2(Math.min(...xs) - 1); o.room.x_max ??= r2(Math.max(...xs) + 1);
  o.room.y_min ??= r2(Math.min(...ys) - 1); o.room.y_max ??= r2(Math.max(...ys) + 1);
  o.room.ceiling ??= 5; o.room.rt60 ??= 1.1;
  o.scale = 1;
  o.ear_height = Number(o.ear_height ?? 1.2);
  o.seats = o.seats && typeof o.seats === 'object' ? o.seats : {};
  o.name = o.name || 'Untitled layout';
  return o;
}

const snapshot = () => JSON.stringify(L);
function commit() { undoStack.push(lastSaved); if (undoStack.length > 200) undoStack.shift(); redoStack.length = 0; persist(); }
let lastSaved = '';
function persist() { lastSaved = snapshot(); try { localStorage.setItem(STORE, lastSaved); } catch (e) {} }
function restore(json) { L = JSON.parse(json); if (sel >= L.speakers.length) sel = -1; rebuildAll(); lastSaved = json; try { localStorage.setItem(STORE, json); } catch (e) {} }
function undo() { if (!undoStack.length) return; redoStack.push(snapshot()); restore(undoStack.pop()); }
function redo() { if (!redoStack.length) return; undoStack.push(snapshot()); restore(redoStack.pop()); }

function setLayout(obj, keepHistory) {
  if (keepHistory && L) undoStack.push(snapshot());
  L = normalise(obj);
  sel = -1;
  rebuildAll();
  persist();
}

// ------------------------------------------------------------------ three.js scene
const view = $('view');
const renderer = new THREE.WebGLRenderer({ antialias: true });
renderer.setPixelRatio(window.devicePixelRatio);
renderer.setClearColor(COL.bg);
renderer.domElement.className = 'gl';
view.prepend(renderer.domElement);
const labels = new CSS2DRenderer();
labels.domElement.style.position = 'absolute';
labels.domElement.style.top = '0';
labels.domElement.style.pointerEvents = 'none';
labels.domElement.className = 'css2d';
view.appendChild(labels.domElement);

const scene = new THREE.Scene();
const persp = new THREE.PerspectiveCamera(45, 1, 0.05, 400);
const ortho = new THREE.OrthographicCamera(-10, 10, 10, -10, -200, 400);
let camera = persp, viewMode = '3d';
const orbit = new OrbitControls(persp, renderer.domElement);
orbit.enableDamping = true;
orbit.dampingFactor = 0.12;
const gizmo = new TransformControls(persp, renderer.domElement);
gizmo.setSize(0.8);
gizmo.addEventListener('dragging-changed', (e) => {
  orbit.enabled = !e.value;
  if (!e.value && gizmoMode === 'rotate' && sel >= 0) updateSpeaker(sel);   // drop any roll the ring added
  if (e.value) dragStart = snapshot();
  else if (dragStart !== null && dragStart !== snapshot()) { undoStack.push(dragStart); redoStack.length = 0; persist(); }
});
let dragStart = null;
let gizmoMode = 'translate';
function attachGizmo() {
  if (sel < 0 || !spkGroup.children[sel]) { gizmo.detach(); return; }
  const g = spkGroup.children[sel];
  gizmo.setMode(gizmoMode);
  gizmo.setSpace(gizmoMode === 'rotate' ? 'local' : 'world');
  gizmo.attach(gizmoMode === 'rotate' ? g.getObjectByName('face') : g);
  applyAxisVisibility();
}
function applyAxisVisibility() {
  if (gizmoMode === 'rotate') { gizmo.showX = true; gizmo.showY = true; gizmo.showZ = false; return; }   // yaw + pitch, no roll
  if (viewMode === 'top') { gizmo.showY = false; gizmo.showX = gizmo.showZ = true; }
  else if (viewMode === 'front') { gizmo.showZ = false; gizmo.showX = gizmo.showY = true; }
  else if (viewMode === 'side') { gizmo.showX = false; gizmo.showY = gizmo.showZ = true; }
  else gizmo.showX = gizmo.showY = gizmo.showZ = true;
}
function setGizmoMode(m) {
  gizmoMode = m;
  for (const b of document.querySelectorAll('#views [data-mode]')) b.classList.toggle('on', b.dataset.mode === m);
  attachGizmo();
}
gizmo.addEventListener('objectChange', () => {
  if (sel < 0) return;
  if (gizmoMode === 'rotate') {
    const face = gizmo.object, v = new THREE.Vector3(0, 0, 1).applyQuaternion(face.quaternion);
    const k = L.speakers[sel], prev = aimOf(k);
    const yaw = r1(((Math.atan2(v.x, -v.z) * 180 / Math.PI) + 360) % 360), pitch = r1(Math.asin(THREE.MathUtils.clamp(v.y, -1, 1)) * 180 / Math.PI);
    // the yaw ring only turns, the pitch ring only tilts
    k.yaw = gizmo.axis === 'X' ? r1(prev.yaw) : yaw;
    k.pitch = gizmo.axis === 'Y' ? r1(prev.pitch) : pitch;
    face.rotation.set(THREE.MathUtils.degToRad(-k.pitch), Math.PI - THREE.MathUtils.degToRad(k.yaw), 0, 'YXZ');
    fillSel(); updateStatus();
    return;
  }
  const g = gizmo.object;
  if (g.position.y < 0) g.position.y = 0;
  if (g.position.y > L.room.ceiling) g.position.y = L.room.ceiling;
  const k = L.speakers[sel];
  k.x = r2(g.position.x); k.y = r2(-g.position.z); k.z = r2(g.position.y);
  updateSpeaker(sel);
  refreshRow(sel);
  updateStatus();
});
scene.add(gizmo.getHelper());

const roomGroup = new THREE.Group(), spkGroup = new THREE.Group(), seatGroup = new THREE.Group();
scene.add(roomGroup, spkGroup, seatGroup);
const T = (x, y, z) => new THREE.Vector3(x, z, -y);

// Speaker aim. yaw: compass direction it faces (0 = towards the stage, clockwise, degrees); pitch: + = up.
// Speakers without yaw/pitch in the layout point at the listener's head (auto).
const isManual = (k) => k.yaw != null || k.pitch != null;
function autoAim(k) {
  const dx = -k.x, dy = -k.y, dz = L.ear_height - k.z, h = Math.hypot(dx, dy);
  return { yaw: h < 1e-6 ? 0 : ((Math.atan2(dx, dy) * 180 / Math.PI) + 360) % 360, pitch: Math.atan2(dz, Math.max(h, 1e-6)) * 180 / Math.PI };
}
const aimOf = (k) => isManual(k) ? { yaw: Number(k.yaw ?? autoAim(k).yaw), pitch: Number(k.pitch ?? 0) } : autoAim(k);
const r1 = (v) => Math.round(v * 10) / 10;

function lines(points, color, opacity = 1) {
  const g = new THREE.BufferGeometry().setFromPoints(points);
  return new THREE.LineSegments(g, new THREE.LineBasicMaterial({ color, transparent: opacity < 1, opacity }));
}
function label(text, cls) {
  const d = document.createElement('div');
  d.className = 'lbl' + (cls ? ' ' + cls : '');
  d.textContent = text;
  return new CSS2DObject(d);
}
function clear(group) {
  for (const c of [...group.children]) {
    c.traverse((o) => { if (o.isCSS2DObject) o.element.remove(); o.geometry?.dispose?.(); });
    group.remove(c);
  }
}

function buildRoom() {
  clear(roomGroup);
  const { x_min: x0, x_max: x1, y_min: y0, y_max: y1, ceiling: h } = L.room;
  const grid = [];
  for (let x = Math.ceil(x0); x <= x1; x++) grid.push(T(x, y0, 0), T(x, y1, 0));
  for (let y = Math.ceil(y0); y <= y1; y++) grid.push(T(x0, y, 0), T(x1, y, 0));
  roomGroup.add(lines(grid, COL.faint));
  const c = [[x0, y0], [x1, y0], [x1, y1], [x0, y1]];
  const floor = [], up = [];
  for (let i = 0; i < 4; i++) {
    const a = c[i], b = c[(i + 1) % 4];
    floor.push(T(a[0], a[1], 0), T(b[0], b[1], 0));
    up.push(T(a[0], a[1], h), T(b[0], b[1], h), T(a[0], a[1], 0), T(a[0], a[1], h));
  }
  roomGroup.add(lines(floor, COL.dim));
  roomGroup.add(lines(up, COL.dim, 0.35));
  // axes through the centre
  roomGroup.add(lines([T(x0, 0, 0), T(x1, 0, 0), T(0, y0, 0), T(0, y1, 0)], COL.dim, 0.45));
  const stage = label('STAGE', 'stage'); stage.position.copy(T(0, y1 + 0.8, 0.05)); roomGroup.add(stage);
  // listener: floor ring + head at ear height
  const ring = new THREE.Mesh(new THREE.RingGeometry(0.28, 0.33, 48), new THREE.MeshBasicMaterial({ color: COL.acc, side: THREE.DoubleSide }));
  ring.rotation.x = -Math.PI / 2; ring.position.y = 0.005; roomGroup.add(ring);
  const ear = L.ear_height;
  roomGroup.add(lines([T(0, 0, 0), T(0, 0, ear)], COL.acc, 0.8));
  const head = new THREE.Mesh(new THREE.SphereGeometry(0.13, 20, 14), new THREE.MeshBasicMaterial({ color: COL.acc, wireframe: true }));
  head.position.copy(T(0, 0, ear)); roomGroup.add(head);
  const nose = lines([T(0, 0.13, ear), T(0, 0.45, ear)], COL.acc); roomGroup.add(nose);
}

const boxGeo = new THREE.BoxGeometry(0.24, 0.36, 0.2);
const edgeGeo = new THREE.EdgesGeometry(boxGeo);
const coneGeo = new THREE.RingGeometry(0.045, 0.075, 24);
function buildSpeakers() {
  clear(spkGroup);
  L.speakers.forEach((k, i) => {
    const g = new THREE.Group();
    g.userData.index = i;
    const body = new THREE.Mesh(boxGeo, new THREE.MeshBasicMaterial({ color: COL.body }));
    body.userData.index = i;
    const edges = new THREE.LineSegments(edgeGeo, new THREE.LineBasicMaterial({ color: COL.fg }));
    const cone = new THREE.Mesh(coneGeo, new THREE.MeshBasicMaterial({ color: COL.fg, side: THREE.DoubleSide }));
    cone.position.set(0, -0.06, 0.101);
    const tweeter = new THREE.Mesh(new THREE.RingGeometry(0.015, 0.03, 16), cone.material);
    tweeter.position.set(0, 0.1, 0.101);
    const face = new THREE.Group();
    face.add(body, edges, cone, tweeter);
    face.name = 'face';
    g.add(face);
    const stem = lines([new THREE.Vector3(0, 0, 0), new THREE.Vector3(0, -1, 0)], COL.dim, 0.5);
    stem.name = 'stem';
    g.add(stem);
    const dot = new THREE.Mesh(new THREE.CircleGeometry(0.06, 16), new THREE.MeshBasicMaterial({ color: COL.dim, side: THREE.DoubleSide }));
    dot.rotation.x = -Math.PI / 2; dot.name = 'dot';
    g.add(dot);
    const lb = label(String(k.ch).padStart(2, '0'));
    lb.position.set(0.22, 0.28, 0); lb.name = 'label';
    g.add(lb);
    spkGroup.add(g);
    updateSpeaker(i);
  });
}

function updateSpeaker(i) {
  const g = spkGroup.children[i];
  if (!g) return;
  const k = L.speakers[i];
  if (gizmo.object !== g || !gizmo.dragging) g.position.copy(T(k.x, k.y, k.z));
  const face = g.getObjectByName('face');
  if (!(gizmo.object === face && gizmo.dragging)) {
    const a = aimOf(k);   // three.js: face +Z is the front; layout yaw az -> rotation.y = pi - az
    face.rotation.set(THREE.MathUtils.degToRad(-a.pitch), Math.PI - THREE.MathUtils.degToRad(a.yaw), 0, 'YXZ');
  }
  const stem = g.getObjectByName('stem');
  stem.geometry.setFromPoints([new THREE.Vector3(0, -0.18, 0), new THREE.Vector3(0, -k.z, 0)]);
  g.getObjectByName('dot').position.y = -k.z + 0.004;
  const on = i === sel;
  face.children[1].material.color.setHex(on ? COL.acc : COL.fg);
  face.children[0].material.color.setHex(on ? 0x3a0805 : COL.body);
  face.children[2].material.color.setHex(on ? COL.acc : COL.fg);
  const lb = g.getObjectByName('label');
  lb.element.textContent = String(k.ch).padStart(2, '0');
  lb.element.className = 'lbl' + (on ? ' sel' : '');
}

function buildSeats() {
  clear(seatGroup);
  for (const [name, s] of Object.entries(L.seats)) {
    const p = T(Number(s.x) || 0, Number(s.y) || 0, 0.01);
    const g = new THREE.Group();
    g.add(lines([new THREE.Vector3(-0.15, 0, 0), new THREE.Vector3(0.15, 0, 0), new THREE.Vector3(0, 0, -0.15), new THREE.Vector3(0, 0, 0.15)], COL.dim));
    const lb = label(name.toUpperCase(), 'seat'); lb.position.set(0, 0.05, 0.25); g.add(lb);
    g.position.copy(p);
    seatGroup.add(g);
  }
}

// ------------------------------------------------------------------ cameras / views
function frameAll() {
  const { x_min: x0, x_max: x1, y_min: y0, y_max: y1, ceiling: h } = L.room;
  const cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, span = Math.max(x1 - x0, y1 - y0, h);
  const centre = T(cx, cy, h * 0.3);
  orbit.target.copy(centre);
  if (viewMode === '3d') {
    // fit the room's bounding sphere, seen from behind-left and above
    const radius = 0.5 * Math.hypot(x1 - x0, y1 - y0, h);
    const vfov = THREE.MathUtils.degToRad(persp.fov), hfov = 2 * Math.atan(Math.tan(vfov / 2) * persp.aspect);
    const dist = radius / Math.sin(Math.min(vfov, hfov) / 2) * 0.92;
    const dir = new THREE.Vector3(-0.32, 0.62, 0.82).normalize();   // three.js axes: x, up, towards the back
    persp.position.copy(centre).addScaledVector(dir, dist);
  } else {
    const W = view.clientWidth, H = view.clientHeight, aspect = W / H;
    let w, hgt;
    if (viewMode === 'top') { ortho.position.copy(T(cx, cy, 80)); ortho.up.set(0, 0, -1); w = x1 - x0; hgt = y1 - y0; }
    else if (viewMode === 'front') { ortho.position.copy(T(cx, y0 - 80, h / 2)); ortho.up.set(0, 1, 0); w = x1 - x0; hgt = h; orbit.target.copy(T(cx, cy, h / 2)); }
    else { ortho.position.copy(T(x1 + 80, cy, h / 2)); ortho.up.set(0, 1, 0); w = y1 - y0; hgt = h; orbit.target.copy(T(cx, cy, h / 2)); }
    const m = 1.28, half = Math.max(w / 2 * m, hgt / 2 * m * aspect);
    ortho.left = -half; ortho.right = half; ortho.top = half / aspect; ortho.bottom = -half / aspect;
    ortho.zoom = 1;
    ortho.lookAt(orbit.target);
    ortho.updateProjectionMatrix();
  }
  orbit.update();
}

function setView(mode) {
  viewMode = mode;
  camera = mode === '3d' ? persp : ortho;
  orbit.object = camera;
  gizmo.camera = camera;
  orbit.enableRotate = mode === '3d';
  for (const b of document.querySelectorAll('#views [data-view]')) b.classList.toggle('on', b.dataset.view === mode);
  $('inset').style.display = $('insetLabel').style.display = mode === '3d' ? '' : 'none';
  applyAxisVisibility();
  frameAll();
}

function resize() {
  const W = view.clientWidth, H = view.clientHeight;
  renderer.setSize(W, H);
  labels.setSize(W, H);
  persp.aspect = W / H;
  persp.updateProjectionMatrix();
  if (viewMode !== '3d') frameAll();
}
new ResizeObserver(resize).observe(view);

// ------------------------------------------------------------------ selection
const ray = new THREE.Raycaster();
let downAt = null;
renderer.domElement.addEventListener('pointerdown', (e) => { downAt = { x: e.clientX, y: e.clientY }; });
renderer.domElement.addEventListener('pointerup', (e) => {
  if (!downAt || e.button !== 0 || gizmo.dragging) return;
  const moved = Math.hypot(e.clientX - downAt.x, e.clientY - downAt.y);
  downAt = null;
  if (moved > 4) return;   // that was an orbit drag
  const r = renderer.domElement.getBoundingClientRect();
  ray.setFromCamera(new THREE.Vector2(((e.clientX - r.left) / r.width) * 2 - 1, -((e.clientY - r.top) / r.height) * 2 + 1), camera);
  const hits = ray.intersectObjects(spkGroup.children, true).filter(h => h.object.userData.index !== undefined);
  if (hits.length) select(hits[0].object.userData.index);
  else if (!gizmo.axis) select(-1);
});

function select(i) {
  const prev = sel;
  sel = i;
  if (prev >= 0) updateSpeaker(prev);
  if (sel >= 0) updateSpeaker(sel);
  attachGizmo();
  fillSel();
  for (const tr of $('spkBody').children) tr.classList.toggle('sel', Number(tr.dataset.i) === sel);
  if (sel >= 0) $('spkBody').children[sel]?.scrollIntoView({ block: 'nearest' });
  updateStatus();
}

// ------------------------------------------------------------------ panel
function fillRoom() {
  $('name').value = L.name;
  for (const inp of document.querySelectorAll('[data-room]')) inp.value = L.room[inp.dataset.room];
  $('ear').value = L.ear_height;
}
for (const inp of document.querySelectorAll('[data-room]'))
  inp.addEventListener('change', () => {
    const v = Number(inp.value);
    if (!Number.isFinite(v)) return fillRoom();
    commit(); L.room[inp.dataset.room] = v; buildRoom(); L.speakers.forEach((_, i) => updateSpeaker(i)); drawInset(); updateStatus(); persist();
  });
$('ear').addEventListener('change', () => { const v = Number($('ear').value); if (!Number.isFinite(v)) return fillRoom(); commit(); L.ear_height = v; buildRoom(); L.speakers.forEach((_, i) => updateSpeaker(i)); persist(); });
$('name').addEventListener('change', () => { commit(); L.name = $('name').value.trim() || 'Untitled layout'; persist(); });

function fillSpeakers() {
  const body = $('spkBody');
  body.innerHTML = '';
  L.speakers.forEach((k, i) => {
    const tr = document.createElement('tr');
    tr.dataset.i = i;
    tr.innerHTML = `<td class="ch"><input data-k="ch" type="number" min="1"></td><td class="n"><input data-k="x" type="number" step="0.05"></td>` +
      `<td class="n"><input data-k="y" type="number" step="0.05"></td><td class="n"><input data-k="z" type="number" step="0.05" min="0"></td>` +
      `<td><input data-k="model" spellcheck="false"></td><td class="x" title="Delete">×</td>`;
    for (const inp of tr.querySelectorAll('input')) {
      inp.value = k[inp.dataset.k];
      inp.addEventListener('focus', () => select(i));
      inp.addEventListener('change', () => {
        const key = inp.dataset.k;
        const v = key === 'model' ? inp.value : Number(inp.value);
        if (key !== 'model' && !Number.isFinite(v)) { inp.value = k[key]; return; }
        commit();
        k[key] = key === 'model' ? v : key === 'ch' ? Math.max(1, Math.round(v)) : r2(key === 'z' ? Math.max(0, v) : v);
        updateSpeaker(i); drawInset(); updateStatus(); persist();
      });
    }
    tr.querySelector('.x').addEventListener('click', () => { commit(); removeSpeaker(i); });
    tr.classList.toggle('sel', i === sel);
    body.appendChild(tr);
  });
  $('spkTitle').textContent = `Speakers  ${L.speakers.length}`;
}
function refreshRow(i) {
  const tr = $('spkBody').children[i];
  if (!tr) return;
  for (const inp of tr.querySelectorAll('input')) if (document.activeElement !== inp) inp.value = L.speakers[i][inp.dataset.k];
}

function fillSeats() {
  const body = $('seatBody');
  body.innerHTML = '';
  for (const [name, s] of Object.entries(L.seats)) {
    const tr = document.createElement('tr');
    tr.innerHTML = `<td><input data-f="name" spellcheck="false"></td><td class="n"><input data-f="x" type="number" step="0.1"></td>` +
      `<td class="n"><input data-f="y" type="number" step="0.1"></td><td class="n"><input data-f="yaw" type="number" step="5"></td><td class="x" title="Delete">×</td>`;
    const [iN, iX, iY, iW] = tr.querySelectorAll('input');
    iN.value = name; iX.value = s.x ?? 0; iY.value = s.y ?? 0; iW.value = s.yaw ?? 0;
    iN.addEventListener('change', () => {
      const nn = iN.value.trim();
      if (!nn || (nn !== name && L.seats[nn])) { iN.value = name; return; }
      commit();
      const entries = Object.entries(L.seats).map(([n, v]) => [n === name ? nn : n, v]);
      L.seats = Object.fromEntries(entries);
      fillSeats(); buildSeats(); persist();
    });
    for (const [inp, f] of [[iX, 'x'], [iY, 'y'], [iW, 'yaw']])
      inp.addEventListener('change', () => { const v = Number(inp.value); if (!Number.isFinite(v)) return; commit(); s[f] = r2(v); buildSeats(); drawInset(); persist(); });
    tr.querySelector('.x').addEventListener('click', () => { commit(); delete L.seats[name]; fillSeats(); buildSeats(); drawInset(); persist(); });
    body.appendChild(tr);
  }
}
$('seatAdd').addEventListener('click', () => {
  commit();
  let n = 1; while (L.seats['seat ' + n]) n++;
  L.seats['seat ' + n] = { x: 0, y: 0, yaw: 0 };
  fillSeats(); buildSeats(); drawInset(); persist();
});

function fillSel() {
  const box = $('selBox');
  if (sel < 0 || !L.speakers[sel]) { box.style.display = 'none'; return; }
  box.style.display = '';
  const k = L.speakers[sel], manual = isManual(k), a = aimOf(k);
  $('selTitle').textContent = `Speaker ${k.ch}`;
  $('aimAuto').classList.toggle('on', !manual);
  $('aimManual').classList.toggle('on', manual);
  for (const [id, v] of [['aimYaw', a.yaw], ['aimPitch', a.pitch]]) {
    const inp = $(id);
    inp.disabled = !manual;
    if (document.activeElement !== inp) inp.value = r1(v);
  }
  $('aimNote').textContent = manual ? 'Drag the rings in Rotate mode (E) or type the angles. Yaw 0 = facing the stage, 90 = facing right.'
                                    : 'Follows the listener: turns and tilts towards the head at ear height.';
}
$('aimAuto').addEventListener('click', () => { if (sel < 0) return; commit(); delete L.speakers[sel].yaw; delete L.speakers[sel].pitch; updateSpeaker(sel); fillSel(); updateStatus(); persist(); });
$('aimManual').addEventListener('click', () => {
  if (sel < 0) return;
  const k = L.speakers[sel];
  if (!isManual(k)) { commit(); const a = autoAim(k); k.yaw = r1(a.yaw); k.pitch = r1(a.pitch); persist(); }
  updateSpeaker(sel); fillSel(); updateStatus();
  setGizmoMode('rotate');
});
for (const [id, key] of [['aimYaw', 'yaw'], ['aimPitch', 'pitch']])
  $(id).addEventListener('change', () => {
    if (sel < 0) return;
    let v = Number($(id).value);
    if (!Number.isFinite(v)) return fillSel();
    if (key === 'yaw') v = ((v % 360) + 360) % 360; else v = THREE.MathUtils.clamp(v, -90, 90);
    commit();
    const k = L.speakers[sel], a = aimOf(k);
    k.yaw = r1(key === 'yaw' ? v : a.yaw); k.pitch = r1(key === 'pitch' ? v : a.pitch);
    updateSpeaker(sel); fillSel(); updateStatus(); persist();
  });

// ------------------------------------------------------------------ editing tools
const nextCh = () => L.speakers.reduce((m, k) => Math.max(m, k.ch), 0) + 1;
function addSpeaker(k) { L.speakers.push({ model: '', ...k, x: r2(k.x), y: r2(k.y), z: r2(k.z), ch: k.ch ?? nextCh() }); }
function removeSpeaker(i) {
  if (i < 0 || i >= L.speakers.length) return;
  L.speakers.splice(i, 1);
  sel = -1; gizmo.detach();
  rebuildAll(); persist();
}

$('addBtn').addEventListener('click', () => {
  commit();
  const base = sel >= 0 ? L.speakers[sel] : { x: 0, y: (L.room.y_max + 0) / 2, z: 1.8, model: '' };
  addSpeaker({ x: base.x + (sel >= 0 ? 0.5 : 0), y: base.y, z: base.z, model: base.model });
  rebuildAll(); select(L.speakers.length - 1); persist();
});
$('delBtn').addEventListener('click', () => { if (sel >= 0) { commit(); removeSpeaker(sel); } else toast('select a speaker first'); });
$('ringBtn').addEventListener('click', () => $('ringForm').classList.toggle('open'));
$('ringCancel').addEventListener('click', () => $('ringForm').classList.remove('open'));
$('ringAdd').addEventListener('click', () => {
  const n = Math.round(Number($('rN').value)), R = Number($('rR').value), z = Number($('rZ').value), a0 = Number($('rA').value), model = $('rM').value;
  if (!(n >= 1 && n <= 64 && R > 0 && z >= 0)) return toast('check the ring values', true);
  commit();
  for (let i = 0; i < n; i++) {
    const a = (a0 + 360 * i / n) * Math.PI / 180;
    addSpeaker({ x: R * Math.sin(a), y: R * Math.cos(a), z, model });
  }
  growRoom();
  rebuildAll(); persist();
  $('ringForm').classList.remove('open');
  toast(`added ${n} speakers`);
});
$('mirrorBtn').addEventListener('click', () => {
  const near = (a, b) => Math.abs(a - b) < 0.05;
  const hasPartner = (k) => L.speakers.some(o => o !== k && near(o.x, -k.x) && near(o.y, k.y) && near(o.z, k.z));
  const todo = sel >= 0 ? [L.speakers[sel]] : L.speakers.filter(k => k.x < -0.05 && !hasPartner(k));
  const fresh = todo.filter(k => Math.abs(k.x) > 0.05 && !hasPartner(k));
  if (!fresh.length) return toast('nothing to mirror');
  commit();
  for (const k of fresh) addSpeaker({ ...k, ch: undefined, x: -k.x, ...(isManual(k) ? { yaw: r1((360 - aimOf(k).yaw) % 360), pitch: aimOf(k).pitch } : {}) });
  rebuildAll(); persist();
  toast(`mirrored ${fresh.length} speaker${fresh.length > 1 ? 's' : ''}`);
});
$('renumBtn').addEventListener('click', () => {
  commit();
  // clockwise from the front, lower rings first
  const ang = (k) => { let a = Math.atan2(k.x, k.y); if (a < -1e-6) a += 2 * Math.PI; return a; };
  const heights = [...new Set(L.speakers.map(k => Math.round(k.z * 2) / 2))].sort((a, b) => a - b);
  L.speakers.sort((a, b) => heights.indexOf(Math.round(a.z * 2) / 2) - heights.indexOf(Math.round(b.z * 2) / 2) || ang(a) - ang(b));
  L.speakers.forEach((k, i) => k.ch = i + 1);
  sel = -1; gizmo.detach();
  rebuildAll(); persist();
});
$('snapBtn').addEventListener('click', () => {
  snap = !snap;
  $('snapBtn').classList.toggle('on', snap);
  gizmo.setTranslationSnap(snap ? 0.25 : null);
  gizmo.setRotationSnap(snap ? THREE.MathUtils.degToRad(15) : null);
});
function growRoom() {
  for (const k of L.speakers) {
    L.room.x_min = Math.min(L.room.x_min, r2(k.x - 0.5)); L.room.x_max = Math.max(L.room.x_max, r2(k.x + 0.5));
    L.room.y_min = Math.min(L.room.y_min, r2(k.y - 0.5)); L.room.y_max = Math.max(L.room.y_max, r2(k.y + 0.5));
    L.room.ceiling = Math.max(L.room.ceiling, r2(k.z + 0.3));
  }
}

// ------------------------------------------------------------------ import / export / send
function exportJson() {
  const out = { ...L, speakers: L.speakers.map(k => ({ ...k })), room: { ...L.room } };
  return JSON.stringify(out, null, 2);
}
$('exportBtn').addEventListener('click', () => {
  const blob = new Blob([exportJson() + '\n'], { type: 'application/json' });
  const a = document.createElement('a');
  a.href = URL.createObjectURL(blob);
  a.download = (L.name || 'layout').replace(/[^\w\- ]+/g, '').trim().replace(/\s+/g, '_') + '.json';
  a.click();
  setTimeout(() => URL.revokeObjectURL(a.href), 1000);
});
$('importBtn').addEventListener('click', () => $('file').click());
$('file').addEventListener('change', async () => { const f = $('file').files[0]; if (f) await importFile(f); $('file').value = ''; });
async function importFile(f) {
  try { setLayout(JSON.parse(await f.text()), true); frameAll(); toast('loaded ' + f.name); }
  catch (e) { toast('not a layout: ' + e.message, true); }
}
let dragDepth = 0;
window.addEventListener('dragenter', (e) => { e.preventDefault(); dragDepth++; $('drop').style.display = 'flex'; });
window.addEventListener('dragleave', () => { if (--dragDepth <= 0) { dragDepth = 0; $('drop').style.display = 'none'; } });
window.addEventListener('dragover', (e) => e.preventDefault());
window.addEventListener('drop', (e) => { e.preventDefault(); dragDepth = 0; $('drop').style.display = 'none'; const f = e.dataTransfer.files[0]; if (f) importFile(f); });
$('newBtn').addEventListener('click', async () => { setLayout(await loadDefault(), true); frameAll(); toast('default layout'); });

$('sendBtn').addEventListener('click', async () => {
  const problems = validate();
  if (problems.some(p => p.fatal)) return toast(problems.find(p => p.fatal).text, true);
  try {
    const r = await fetch('./layout', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: exportJson() });
    if (!r.ok) throw new Error(await r.text() || r.status);
    toast('sent to the Room');
  } catch (e) {
    toast(location.protocol === 'file:' || !(await isServedByRoom())
      ? 'open the editor from the Room (Layout editor) to send directly - or Export JSON and load it with LAYOUT'
      : 'the Room refused the layout: ' + e.message, true);
  }
});
async function isServedByRoom() { try { return (await fetch('./state', { cache: 'no-store' })).ok; } catch (e) { return false; } }

// ------------------------------------------------------------------ checks / status
function validate() {
  const out = [];
  const seen = new Map();
  for (const k of L.speakers) seen.set(k.ch, (seen.get(k.ch) || 0) + 1);
  const dup = [...seen].filter(([, n]) => n > 1).map(([c]) => c);
  if (dup.length) out.push({ text: 'duplicate channel ' + dup.join(', '), fatal: true });
  if (L.speakers.length > 64) out.push({ text: 'more than 64 speakers', fatal: true });
  const outside = L.speakers.filter(k => k.x < L.room.x_min || k.x > L.room.x_max || k.y < L.room.y_min || k.y > L.room.y_max || k.z > L.room.ceiling);
  if (outside.length) out.push({ text: 'outside the room: ' + outside.map(k => k.ch).join(', ') });
  if (L.room.x_min >= L.room.x_max || L.room.y_min >= L.room.y_max) out.push({ text: 'room size is inverted', fatal: true });
  return out;
}
function updateStatus() {
  const parts = [];
  if (sel >= 0) {
    const k = L.speakers[sel];
    const d = Math.hypot(k.x, k.y, k.z - L.ear_height);
    const az = ((Math.atan2(k.x, k.y) * 180 / Math.PI) + 360) % 360;
    const el = Math.asin((k.z - L.ear_height) / Math.max(d, 1e-6)) * 180 / Math.PI;
    const a = aimOf(k);
    parts.push(`speaker ${k.ch} · ${d.toFixed(2)} m from centre · azimuth ${az.toFixed(0)}° · elevation ${el.toFixed(0)}°`);
    parts.push(isManual(k) ? `aim: yaw ${a.yaw.toFixed(0)}° · pitch ${a.pitch.toFixed(0)}°` : 'aim: at the listener');
  }
  parts.push(`${L.speakers.length} speakers · ${Object.keys(L.seats).length} seats`);
  const st = $('status');
  st.innerHTML = parts.map(p => `<div>${p}</div>`).join('') + validate().map(p => `<div class="warn">${p.text}</div>`).join('');
  drawInset();
}

let toastTimer = 0;
function toast(text, err) {
  const t = $('toast');
  t.textContent = text; t.className = err ? 'err' : ''; t.style.display = 'block';
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => t.style.display = 'none', err ? 5000 : 2200);
}

// ------------------------------------------------------------------ top inset
function drawInset() {
  const c = $('inset'), g = c.getContext('2d');
  const { x_min: x0, x_max: x1, y_min: y0, y_max: y1 } = L.room;
  const pad = 22, sc = Math.min((c.width - 2 * pad) / (x1 - x0), (c.height - 2 * pad - 10) / (y1 - y0));
  const ox = (c.width - sc * (x1 - x0)) / 2, oy = 14 + (c.height - 14 - sc * (y1 - y0)) / 2;
  const P = (x, y) => [ox + (x - x0) * sc, oy + (y1 - y) * sc];
  g.fillStyle = '#0b0b0a'; g.fillRect(0, 0, c.width, c.height);
  g.strokeStyle = '#2a2824'; g.lineWidth = 1;
  g.strokeRect(...P(x0, y1), (x1 - x0) * sc, (y1 - y0) * sc);
  const maxZ = Math.max(...L.speakers.map(k => k.z), 0.1);
  L.speakers.forEach((k, i) => {
    const [px, py] = P(k.x, k.y);
    const high = k.z > L.ear_height + 1.5;
    g.strokeStyle = i === sel ? '#e0140c' : high ? '#7d776b' : '#ede8dc';
    g.lineWidth = 1.5;
    g.strokeRect(px - 3.5, py - 4.5, 7, 9);
  });
  for (const s of Object.values(L.seats)) { const [px, py] = P(s.x, s.y); g.strokeStyle = '#7d776b'; g.beginPath(); g.moveTo(px - 3, py); g.lineTo(px + 3, py); g.moveTo(px, py - 3); g.lineTo(px, py + 3); g.stroke(); }
  const [cx, cy] = P(0, 0);
  g.strokeStyle = '#e0140c'; g.beginPath(); g.arc(cx, cy, 4.5, 0, 2 * Math.PI); g.stroke();
  // where the 3D camera looks from
  if (viewMode === '3d') {
    const p = persp.position, t = orbit.target;
    const [ax, ay] = P(p.x, -p.z), [bx, by] = P(t.x, -t.z);
    g.strokeStyle = 'rgba(125,119,107,.6)'; g.setLineDash([3, 3]); g.beginPath(); g.moveTo(ax, ay); g.lineTo(bx, by); g.stroke(); g.setLineDash([]);
  }
  void maxZ;
}

// ------------------------------------------------------------------ keys
window.addEventListener('keydown', (e) => {
  const typing = ['INPUT', 'TEXTAREA'].includes(document.activeElement?.tagName);
  const mod = e.metaKey || e.ctrlKey;
  if (mod && e.key.toLowerCase() === 'z') { e.preventDefault(); e.shiftKey ? redo() : undo(); return; }
  if (mod && e.key.toLowerCase() === 'y') { e.preventDefault(); redo(); return; }
  if (typing) return;
  if ((e.key === 'Delete' || e.key === 'Backspace') && sel >= 0) { e.preventDefault(); commit(); removeSpeaker(sel); }
  else if (e.key === 'Escape') select(-1);
  else if (e.key.toLowerCase() === 'd' && sel >= 0) { commit(); const k = L.speakers[sel]; addSpeaker({ ...k, ch: undefined, x: k.x + 0.5 }); rebuildAll(); select(L.speakers.length - 1); persist(); }
  else if (e.key.toLowerCase() === 'f') frameAll();
  else if (e.key.toLowerCase() === 'w') setGizmoMode('translate');
  else if (e.key.toLowerCase() === 'e' || e.key.toLowerCase() === 'r') setGizmoMode('rotate');
  else if (['1', '2', '3', '4'].includes(e.key)) setView(['3d', 'top', 'front', 'side'][Number(e.key) - 1]);
});
for (const b of document.querySelectorAll('#views [data-view]')) b.addEventListener('click', () => setView(b.dataset.view));
for (const b of document.querySelectorAll('#views [data-mode]')) b.addEventListener('click', () => setGizmoMode(b.dataset.mode));

// ------------------------------------------------------------------ boot
function rebuildAll() {
  fillRoom(); buildRoom(); buildSpeakers(); buildSeats(); fillSpeakers(); fillSeats();
  attachGizmo();
  fillSel();
  updateStatus();
}

async function loadDefault() {
  // served by the Room: its current layout; from the repo: the plugin's default layout
  for (const url of ['./layout.json', '../resources/layout_default.json']) {
    try { const r = await fetch(url, { cache: 'no-store' }); if (r.ok) return await r.json(); } catch (e) {}
  }
  return FALLBACK;
}

(async () => {
  let start = null;
  const fromRoom = await isServedByRoom();
  if (!fromRoom) { try { const s = localStorage.getItem(STORE); if (s) start = JSON.parse(s); } catch (e) {} }
  if (!start) start = await loadDefault();
  try { setLayout(start); } catch (e) { setLayout(FALLBACK); }
  undoStack.length = 0;
  resize();
  setView('3d');
  renderer.setAnimationLoop(() => {
    orbit.update();
    renderer.render(scene, camera);
    labels.render(scene, camera);
    if (viewMode === '3d') drawInsetThrottled();
  });
  // for automated tests: screen position of a layout point (x, y, z in metres)
  const screenOf = (x, y, z) => { const v = T(x, y, z).project(camera); const r = renderer.domElement.getBoundingClientRect(); return [r.left + (v.x + 1) / 2 * r.width, r.top + (1 - v.y) / 2 * r.height]; };
  window.__editor = { get layout() { return L; }, get selected() { return sel; }, get gizmoAxis() { return gizmo.axis; }, select, setView, exportJson, validate, screenOf };
})();
let lastInset = 0;
function drawInsetThrottled() { const t = performance.now(); if (t - lastInset > 150) { lastInset = t; drawInset(); } }
