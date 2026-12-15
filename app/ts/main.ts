// FootPedal configurator UI (single screen, after Lea's Figma design).
// Plain TypeScript over semantic HTML; talks to the Rust backend through
// Tauri commands (window.__TAURI__ with withGlobalTauri). Classic script.

interface PedalView {
  enabled: boolean;
  kind: "none" | "key" | "mouse" | "scroll" | "unknown";
  modifiers: number;
  key: number;
  button: number;
  vertical: number;
  horizontal: number;
  description: string;
}
interface ConfigView { pedals: PedalView[]; saved_on_device: boolean; save_number: number; }
interface Overview {
  link: "USB" | "Bluetooth";
  port: string; firmware: string; protocol: number; transport: string; usb_connected: boolean;
  bluetooth: string; settings: string; battery: number | null; pairing_seconds_left: number;
}
interface KeyChoice { group: string; name: string; usage: number; }
interface Catalog { keys: KeyChoice[]; modifiers: [string, number][]; }
interface HelperStatus { available: boolean; enabled: boolean; running: boolean; inputMonitoring: boolean; accessibility: boolean; pedalSeen: boolean; }
interface InputRecord { time: string; pedal: number; label: string; pressed: boolean; }

interface Window {
  __TAURI__?: { core: { invoke<T>(cmd: string, args?: Record<string, unknown>): Promise<T> } };
}

function invoke<T>(cmd: string, args?: Record<string, unknown>): Promise<T> {
  const t = window.__TAURI__;
  if (!t) return Promise.reject("This page must run inside the FootPedal app.");
  return t.core.invoke<T>(cmd, args);
}

const $ = <T extends HTMLElement = HTMLElement>(id: string): T => {
  const el = document.getElementById(id);
  if (!el) throw new Error(`missing #${id}`);
  return el as T;
};

function el<K extends keyof HTMLElementTagNameMap>(tag: K, props: Partial<HTMLElementTagNameMap[K]> = {}, ...kids: (Node | string)[]): HTMLElementTagNameMap[K] {
  const e = document.createElement(tag);
  Object.assign(e, props);
  for (const k of kids) e.append(k);
  return e;
}

const MOUSE: [string, string, number][] = [["Left button", "Left click", 0x01], ["Right button", "Right click", 0x02], ["Middle button", "Middle click", 0x04], ["Back button", "Back", 0x08], ["Forward button", "Forward", 0x10]];
const DIRECTIONS: [string, "v" | "h", number, string][] = [["Down", "v", -1, "↓"], ["Up", "v", 1, "↑"], ["Left", "h", -1, "←"], ["Right", "h", 1, "→"]];
const SHORT_MODS: [number, string][] = [[0x01, "Ctrl"], [0x02, "Shift"], [0x04, "Alt"], [0x08, "Cmd"], [0x10, "R-Ctrl"], [0x20, "R-Shift"], [0x40, "R-Alt"], [0x80, "R-Cmd"]];
const pad2 = (n: number) => String(n).padStart(2, "0");

let catalog: Catalog = { keys: [], modifiers: [] };
let saved: PedalView[] | null = null;   // what the FootPedal has
let draft: PedalView[] | null = null;   // what the editor shows (Apply changes it; Save sends it)
let pressed: boolean[] = [false, false, false];
let editing: number | null = null;      // pedal index open in the assign dialog
let connected = false;
let inputLog: InputRecord[] = [];

// Shown while no FootPedal is connected: the last settings read from one, or
// the built-in defaults (pedal 1 Shift, 2 Ctrl, 3 Alt) if none was ever seen.
const LAST_CONFIG_KEY = "lastConfig";
function keyPedal(modifiers: number): PedalView {
  return { enabled: true, kind: "key", modifiers, key: 0, button: 0, vertical: 0, horizontal: 0, description: "" };
}
const DEFAULT_PEDALS: PedalView[] = [keyPedal(2), keyPedal(1), keyPedal(4)];
let showingDefaults = false;   // true while the list shows the built-in defaults, not a pedal's settings

function rememberConfig(p: PedalView[]): void {
  localStorage.setItem(LAST_CONFIG_KEY, JSON.stringify(p));
  showingDefaults = false;
}
function lastKnownConfig(): PedalView[] {
  try {
    const p = JSON.parse(localStorage.getItem(LAST_CONFIG_KEY) ?? "null") as PedalView[] | null;
    if (Array.isArray(p) && p.length === 3) return p;
  } catch { /* fall through to defaults */ }
  showingDefaults = true;
  return clone(DEFAULT_PEDALS);
}

// ---------------------------------------------------------------- labels

function keyName(usage: number): string {
  return catalog.keys.find((k) => k.usage === usage)?.name ?? `0x${usage.toString(16).toUpperCase()}`;
}

/** Short label for the key chip, e.g. "Ctrl", "Ctrl+C", "Left click", "Scroll ↓3". */
function chipLabel(v: PedalView): string {
  switch (v.kind) {
    case "key": {
      const parts = SHORT_MODS.filter(([b]) => v.modifiers & b).map(([, n]) => n);
      if (v.key) parts.push(keyName(v.key));
      return parts.join("+") || "—";
    }
    case "mouse": return MOUSE.find(([, , b]) => b === v.button)?.[1] ?? "Mouse";
    case "scroll": {
      const amount = v.vertical || v.horizontal;
      const d = DIRECTIONS.find(([, axis, sign]) => (axis === "v" ? v.vertical : v.horizontal) * sign > 0) ?? DIRECTIONS[0];
      return `Scroll ${d[3]}${Math.abs(amount)}`;
    }
    case "none": return "None";
    default: return "Unknown";
  }
}

/** Spoken/long description, e.g. "Ctrl + C", "scroll down 3 steps". */
function longLabel(v: PedalView): string {
  switch (v.kind) {
    case "key": {
      const mods = catalog.modifiers.filter(([, b]) => v.modifiers & b).map(([n]) => n);
      return [...mods, ...(v.key ? [keyName(v.key)] : [])].join(" + ");
    }
    case "mouse": return (MOUSE.find(([, , b]) => b === v.button)?.[0] ?? "mouse button").toLowerCase();
    case "scroll": {
      const d = DIRECTIONS.find(([, axis, sign]) => (axis === "v" ? v.vertical : v.horizontal) * sign > 0) ?? DIRECTIONS[0];
      const n = Math.abs(v.vertical || v.horizontal);
      return `scroll ${d[0].toLowerCase()} ${n} ${n === 1 ? "step" : "steps"}`;
    }
    case "none": return "nothing";
    default: return "an unknown action";
  }
}

function same(a: PedalView, b: PedalView): boolean {
  if (a.enabled !== b.enabled || a.kind !== b.kind) return false;
  if (a.kind === "key") return a.modifiers === b.modifiers && a.key === b.key;
  if (a.kind === "mouse") return a.button === b.button;
  if (a.kind === "scroll") return a.vertical === b.vertical && a.horizontal === b.horizontal;
  return true;
}
const clone = (p: PedalView[]) => p.map((v) => ({ ...v }));
const isDirty = () => !!saved && !!draft && draft.some((v, i) => !same(v, saved![i]));

// ---------------------------------------------------------------- messages

function setMessage(id: string, text: string, isError = false): void {
  const m = $(id);
  m.textContent = text;
  m.classList.toggle("error", isError);
}
function announce(text: string): void {
  const live = $("live-announce");
  live.textContent = "";
  window.setTimeout(() => { live.textContent = text; }, 30);
}

// ---------------------------------------------------------------- rendering

function renderAssignments(): void {
  const list = $("assignments");
  list.replaceChildren();
  (draft ?? []).forEach((v, i) => {
    const n = i + 1;
    const changed = !!saved && !same(v, saved[i]);
    const li = el("li", { className: "assignment", id: `row-${n}` });
    li.classList.toggle("held", pressed[i] && v.enabled);
    li.classList.toggle("selected", editing === i);
    li.classList.toggle("disabled", !v.enabled);
    const button = el("button", { type: "button", className: "assignment-button", id: `row-${n}-button` });
    if (!connected) button.setAttribute("aria-disabled", "true");
    button.append(
      el("span", { className: "assignment-name", textContent: `Pedal ${pad2(n)}` }),
      el("span", {
        className: `assignment-tag${v.enabled ? "" : " off"}`,
        textContent: !v.enabled ? "Off" : pressed[i] ? "Held" : "",
      }),
      el("span", { className: "chip", textContent: chipLabel(v) }),
      el("span", { className: "visually-hidden", textContent: `${v.enabled ? `: ${longLabel(v)}` : ": turned off"}${changed ? " (changed, not saved)" : ""}${connected ? ". Change" : ". Connect the FootPedal to change it"}` }),
    );
    // The chip already shows the short label; hide it from screen readers in favour of the long one.
    button.querySelector(".chip")!.setAttribute("aria-hidden", "true");
    button.addEventListener("click", () => openAssign(i));
    li.append(button);
    list.append(li);
  });
  renderDevice();
  renderActions();
}

function renderDevice(): void {
  const held: number[] = [];
  for (let i = 0; i < 3; i++) {
    const m = $(`marker-${i + 1}`);
    const isHeld = pressed[i] && !!draft && draft[i].enabled;
    if (isHeld) held.push(i);
    m.classList.toggle("held", isHeld);
    m.classList.toggle("selected", editing === i);
  }
  const caption = $("device-caption");
  if (held.length && draft) {
    caption.textContent = `${held.map((i) => pad2(i + 1)).join(" + ")} · ${held.map((i) => chipLabel(draft![i])).join(" + ")} held`;
    caption.classList.add("live");
  } else {
    caption.textContent = editing !== null ? `Pedal ${pad2(editing + 1)}`
      : connected ? "No pedal pressed"
      : showingDefaults ? "Not connected · default settings"
      : "Not connected · last known settings";
    caption.classList.remove("live");
  }
}

function renderActions(): void {
  const dirty = isDirty();
  // Nothing that changes the settings works while no FootPedal is connected.
  $("undo-button").setAttribute("aria-disabled", String(!dirty || !connected));
  $("save-button").setAttribute("aria-disabled", String(!dirty || !connected));
  $("reset-button").setAttribute("aria-disabled", String(!connected));
}

function renderHistory(): void {
  const list = $("history-list");
  list.replaceChildren();
  $("history-empty").hidden = inputLog.length > 0;
  list.hidden = inputLog.length === 0;
  for (const r of inputLog) {
    const li = el("li", { className: "record" });
    li.append(
      el("span", { className: "record-time", textContent: r.time }),
      el("span", { className: "record-pedal", textContent: pad2(r.pedal) }),
      el("span", { className: "record-key", textContent: r.label }),
      el("span", { className: `record-event ${r.pressed ? "pressed" : "released"}`, textContent: r.pressed ? "↓ Pressed" : "↑ Released" }),
    );
    list.append(li);
  }
}

// ---------------------------------------------------------------- connection and polling

function setConnection(online: boolean, text: string): void {
  const p = $("connection-text").parentElement!;
  p.classList.toggle("offline", !online);
  ($<HTMLImageElement>("status-light")).src = online ? "assets/status-light-on.svg" : "assets/status-light-off.svg";
  if ($("connection-text").textContent !== text) $("connection-text").textContent = text;
}

async function refreshOverview(): Promise<boolean> {
  try {
    const o = await invoke<Overview>("overview");
    connected = true;
    // How this app reaches the FootPedal (not the same as how it types).
    const via = o.link === "Bluetooth" ? "Connected by Bluetooth" : "Connected by USB";
    setConnection(true, via);
    $("fact-transport").textContent = o.transport === "None" ? "Not sending to a computer right now" : o.transport;
    $("fact-bluetooth").textContent = o.pairing_seconds_left > 0 ? `${o.bluetooth} · pairing open for ${o.pairing_seconds_left} s` : o.bluetooth;
    $("fact-settings").textContent = o.settings;
    $("fact-battery").textContent = o.battery === null ? "Not reported by this FootPedal" : `${o.battery}%`;
    $("fact-firmware").textContent = o.firmware;
    return true;
  } catch (e) {
    connected = false;
    setConnection(false, "Offline");
    setMessage("message", String(e), true);
    return false;
  }
}

async function loadConfig(): Promise<void> {
  try {
    const c = await invoke<ConfigView>("get_config");
    saved = clone(c.pedals);
    draft = clone(c.pedals);
    rememberConfig(c.pedals);
    setMessage("message", "");
  } catch (e) {
    setMessage("message", String(e), true);
  }
  renderAssignments();
}

async function connect(): Promise<void> {
  if (await refreshOverview()) await loadConfig();
  else renderAssignments();
}

function now(): string {
  const d = new Date();
  return `${pad2(d.getHours())}:${pad2(d.getMinutes())}:${pad2(d.getSeconds())}`;
}

async function poll(): Promise<void> {
  let delay = 150;
  try {
    const next = await invoke<boolean[]>("pedal_state");
    if (!connected) await connect();
    next.forEach((on, i) => {
      if (on === pressed[i]) return;
      const label = saved ? chipLabel(saved[i]) : "—";
      inputLog.unshift({ time: now(), pedal: i + 1, label, pressed: on });
      inputLog = inputLog.slice(0, 20);
      announce(`Pedal ${i + 1} ${on ? "pressed" : "released"}${saved ? `: ${longLabel(saved[i])}` : ""}`);
    });
    const changed = next.some((on, i) => on !== pressed[i]);
    pressed = next;
    if (changed) { renderAssignments(); renderHistory(); }
  } catch {
    if (connected) {
      connected = false;
      pressed = [false, false, false];
      setConnection(false, "Offline");
      setMessage("message", "The FootPedal was disconnected. Connect it with a USB data cable, or make sure it is on and paired over Bluetooth.", true);
      renderAssignments();
    }
    delay = 1500;
  }
  window.setTimeout(() => void poll(), delay);
}

// ---------------------------------------------------------------- assign dialog

function fillSelects(): void {
  const key = $<HTMLSelectElement>("assign-key");
  key.replaceChildren(el("option", { value: "0", textContent: "None (only the keys ticked below)" }));
  let group: HTMLOptGroupElement | null = null;
  for (const k of catalog.keys) {
    if (!group || group.label !== k.group) { group = el("optgroup", { label: k.group }); key.append(group); }
    group.append(el("option", { value: String(k.usage), textContent: k.name }));
  }
  const mods = $("assign-mods");
  mods.replaceChildren();
  for (const [name, bit] of catalog.modifiers) {
    const id = `assign-mod-${bit}`;
    mods.append(el("div", { className: "check" }, el("input", { type: "checkbox", id, value: String(bit) }), el("label", { htmlFor: id, textContent: name })));
  }
  const mouse = $<HTMLSelectElement>("assign-mouse");
  for (const [t, , v] of MOUSE) mouse.append(el("option", { value: String(v), textContent: t }));
  const dir = $<HTMLSelectElement>("assign-dir");
  for (const [t] of DIRECTIONS) dir.append(el("option", { value: t, textContent: t }));
  const amount = $<HTMLSelectElement>("assign-amount");
  for (let i = 1; i <= 10; i++) amount.append(el("option", { value: String(i), textContent: `${i} ${i === 1 ? "step" : "steps"}` }));
}

function syncAssignVisibility(): void {
  const kind = $<HTMLSelectElement>("assign-kind").value;
  $("assign-keygroup").hidden = kind !== "key";
  $("assign-mousegroup").hidden = kind !== "mouse";
  $("assign-scrollgroup").hidden = kind !== "scroll";
}

function openAssign(i: number): void {
  if (!draft || !connected) return;
  editing = i;
  const v = draft[i];
  $("assign-title").textContent = `Pedal ${pad2(i + 1)}`;
  $<HTMLSelectElement>("assign-kind").value = v.kind === "unknown" ? "none" : v.kind;
  $<HTMLSelectElement>("assign-key").value = String(v.key);
  for (const [, bit] of catalog.modifiers) $<HTMLInputElement>(`assign-mod-${bit}`).checked = (v.modifiers & bit) !== 0;
  $<HTMLSelectElement>("assign-mouse").value = String(v.button || 1);
  const d = DIRECTIONS.find(([, axis, sign]) => (axis === "v" ? v.vertical : v.horizontal) * sign > 0) ?? DIRECTIONS[0];
  $<HTMLSelectElement>("assign-dir").value = d[0];
  $<HTMLSelectElement>("assign-amount").value = String(Math.max(1, Math.abs(v.vertical || v.horizontal || 1)));
  $<HTMLInputElement>("assign-enabled").checked = v.enabled;
  clearAssignError();
  syncAssignVisibility();
  renderAssignments();
  $<HTMLDialogElement>("assign-dialog").showModal();
  $("assign-kind").focus();
}

function readAssign(): PedalView {
  const kind = $<HTMLSelectElement>("assign-kind").value as PedalView["kind"];
  let modifiers = 0;
  for (const [, bit] of catalog.modifiers) if ($<HTMLInputElement>(`assign-mod-${bit}`).checked) modifiers |= bit;
  const [, axis, sign] = DIRECTIONS.find(([t]) => t === $<HTMLSelectElement>("assign-dir").value) ?? DIRECTIONS[0];
  const amount = Number($<HTMLSelectElement>("assign-amount").value) * sign;
  return {
    enabled: $<HTMLInputElement>("assign-enabled").checked,
    kind,
    modifiers: kind === "key" ? modifiers : 0,
    key: kind === "key" ? Number($<HTMLSelectElement>("assign-key").value) : 0,
    button: kind === "mouse" ? Number($<HTMLSelectElement>("assign-mouse").value) : 0,
    vertical: kind === "scroll" && axis === "v" ? amount : 0,
    horizontal: kind === "scroll" && axis === "h" ? amount : 0,
    description: "",
  };
}

function clearAssignError(): void {
  $("assign-error").hidden = true;
  $("assign-key").removeAttribute("aria-invalid");
  $("assign-key").removeAttribute("aria-describedby");
}

function closeAssign(): void {
  const i = editing;
  stopRecording(null);
  $<HTMLDialogElement>("assign-dialog").close();
  editing = null;
  renderAssignments();
  if (i !== null) $(`row-${i + 1}-button`).focus();   // back to the pedal that was edited
}

function applyAssign(ev: Event): void {
  ev.preventDefault();
  if (editing === null || !draft) return;
  const v = readAssign();
  if (v.kind === "key" && v.key === 0 && v.modifiers === 0) {
    const err = $("assign-error");
    err.textContent = "Choose a key, or tick at least one key to hold down.";
    err.hidden = false;
    $("assign-key").setAttribute("aria-invalid", "true");
    $("assign-key").setAttribute("aria-describedby", "assign-error");
    $("assign-key").focus();
    return;
  }
  const i = editing;
  draft[i] = v;
  closeAssign();
  setMessage("message", isDirty()
    ? `Pedal ${i + 1} is now ${v.enabled ? longLabel(v) : "off"}. Choose Save to keep it on the FootPedal.`
    : `Pedal ${i + 1} is unchanged.`);
}

// ---------------------------------------------------------------- shortcut recording (inside the assign dialog)

const CODE_NAMES: Record<string, string> = {
  Enter: "ENTER", Backspace: "BACKSPACE", Tab: "TAB", Space: "SPACE", Minus: "MINUS", Equal: "EQUAL",
  BracketLeft: "LEFTBRACKET", BracketRight: "RIGHTBRACKET", Backslash: "BACKSLASH", Semicolon: "SEMICOLON",
  Quote: "QUOTE", Backquote: "GRAVE", Comma: "COMMA", Period: "PERIOD", Slash: "SLASH", CapsLock: "CAPSLOCK",
  PrintScreen: "PRINTSCREEN", ScrollLock: "SCROLLLOCK", Pause: "PAUSE", Insert: "INSERT", Home: "HOME",
  PageUp: "PAGEUP", Delete: "DELETE", End: "END", PageDown: "PAGEDOWN",
  ArrowRight: "RIGHT", ArrowLeft: "LEFT", ArrowDown: "DOWN", ArrowUp: "UP",
};
function usageForCode(code: string): number | undefined {
  let name: string | undefined;
  if (/^Key[A-Z]$/.test(code)) name = code.slice(3);
  else if (/^Digit[0-9]$/.test(code)) name = code.slice(5);
  else if (/^F([1-9]|1[0-9]|2[0-4])$/.test(code)) name = code;
  else name = CODE_NAMES[code];
  return catalog.keys.find((k) => k.name === name)?.usage;
}

let recording = false;
function startRecording(): void {
  recording = true;
  const b = $("assign-record");
  b.textContent = "Recording… press the shortcut (Escape cancels)";
  b.setAttribute("aria-pressed", "true");
  announce("Recording. Press the keys of the shortcut together, or Escape to cancel.");
}
function stopRecording(text: string | null): void {
  if (!recording) return;
  recording = false;
  const b = $("assign-record");
  b.textContent = "Record a shortcut instead";
  b.removeAttribute("aria-pressed");
  if (text) announce(text);
}

document.addEventListener("keydown", (e) => {
  if (!recording) return;
  e.preventDefault();
  e.stopPropagation();
  if (e.code === "Escape") return stopRecording("Recording cancelled.");
  if (["ShiftLeft", "ShiftRight", "ControlLeft", "ControlRight", "AltLeft", "AltRight", "MetaLeft", "MetaRight"].includes(e.code)) return;
  const usage = usageForCode(e.code);
  if (usage === undefined) return stopRecording("That key can't be used. Choose a key from the list instead.");
  $<HTMLSelectElement>("assign-kind").value = "key";
  const mods: [boolean, number][] = [[e.ctrlKey, 0x01], [e.shiftKey, 0x02], [e.altKey, 0x04], [e.metaKey, 0x08]];
  for (const [on, bit] of mods) $<HTMLInputElement>(`assign-mod-${bit}`).checked = on;
  $<HTMLSelectElement>("assign-key").value = String(usage);
  syncAssignVisibility();
  const names = mods.filter(([on]) => on).map(([, bit]) => catalog.modifiers.find(([, b]) => b === bit)?.[0]);
  stopRecording(`Recorded ${[...names, keyName(usage)].join(" + ")}. Choose Apply to use it.`);
  $("assign-record").focus();
}, true);

// ---------------------------------------------------------------- save, undo, reset

async function save(): Promise<void> {
  if (!isDirty() || !draft) return;
  if (!connected) return setMessage("message", "Not saved: the FootPedal is not connected.", true);
  const button = $("save-button");
  button.setAttribute("aria-disabled", "true");
  setMessage("message", "Saving to the FootPedal…");
  try {
    const c = await invoke<ConfigView>("save_config", { pedals: draft });
    saved = clone(c.pedals);
    draft = clone(c.pedals);
    rememberConfig(c.pedals);
    setMessage("message", "Saved. The FootPedal uses the new settings now, and keeps them when unplugged.");
  } catch (e) {
    setMessage("message", `Not saved. ${String(e)} Your previous settings are still on the FootPedal.`, true);
  }
  renderAssignments();
}

function undo(): void {
  if (!connected) return;
  if (!isDirty() || !saved) return;
  draft = clone(saved);
  renderAssignments();
  setMessage("message", "Changes undone. The pedals show what is saved on the FootPedal.");
}

function confirmAction(title: string, text: string, ok: string): Promise<boolean> {
  const dlg = $<HTMLDialogElement>("confirm-dialog");
  $("confirm-title").textContent = title;
  $("confirm-text").textContent = text;
  $("confirm-ok").textContent = ok;
  return new Promise((resolve) => {
    const done = (v: boolean) => { dlg.close(); resolve(v); };
    $("confirm-ok").onclick = () => done(true);
    $("confirm-cancel").onclick = () => done(false);
    dlg.oncancel = (e) => { e.preventDefault(); done(false); };
    dlg.showModal();
    $("confirm-cancel").focus();   // the safe choice has focus first
  });
}

async function reset(): Promise<void> {
  if (!connected) return;
  const ok = await confirmAction("Restore the default pedal actions?",
    "All three pedals go back to: pedal 1 Shift, pedal 2 Ctrl, pedal 3 Alt (Option). This replaces what is saved on the FootPedal now. Bluetooth pairings are not affected.",
    "Restore defaults");
  $("reset-button").focus();
  if (!ok) return setMessage("message", "Nothing changed.");
  try {
    const c = await invoke<ConfigView>("reset_defaults");
    saved = clone(c.pedals);
    draft = clone(c.pedals);
    rememberConfig(c.pedals);
    setMessage("message", "The default pedal actions are restored on the FootPedal.");
  } catch (e) {
    setMessage("message", `Nothing changed. ${String(e)}`, true);
  }
  renderAssignments();
}

// ---------------------------------------------------------------- Mac helper

// macOS applies a modifier only to keys of the keyboard that holds it, so the
// FootPedal Helper (mac-helper/) adds the pedal's held modifiers to every
// keyboard. Shown on a Mac only.
const isMac = navigator.platform.startsWith("Mac");
let helperTimer = 0;
let helperBusy = false;

function helperText(s: HelperStatus): string {
  if (!s.enabled) return "Off.";
  if (!s.running) return "Turned on but not running. Turn it off and on again.";
  const missing: string[] = [];
  if (!s.inputMonitoring) missing.push("Input Monitoring");
  if (!s.accessibility) missing.push("Accessibility");
  if (missing.length) return `Needs permission: ${missing.join(" and ")}.`;
  return "On. Shift, Control, Option and Command now work across the pedal and every keyboard."
    + (s.pedalSeen ? "" : " No FootPedal found right now.");
}

function renderHelper(s: HelperStatus): void {
  $("helper-section").hidden = !isMac;
  $("helper-unavailable").hidden = s.available;
  $("helper-controls").hidden = !s.available;
  if (!s.available) return;
  $<HTMLInputElement>("helper-enabled").checked = s.enabled;
  const text = helperText(s);
  const status = $("helper-status");
  if (status.textContent !== text) status.textContent = text;   // no repeat announcements
  const needs = s.enabled && s.running && (!s.inputMonitoring || !s.accessibility);
  $("helper-permissions").hidden = !needs;
  $("helper-open-input").hidden = s.inputMonitoring;
  $("helper-open-access").hidden = s.accessibility;
}

async function refreshHelper(): Promise<void> {
  if (!isMac || helperBusy) return;   // an action in flight renders its own answer
  try {
    renderHelper(await invoke<HelperStatus>("helper_status"));
  } catch (e) {
    $("helper-section").hidden = false;
    $("helper-status").textContent = String(e);
  }
}

async function helperAction(cmd: string, args?: Record<string, unknown>): Promise<void> {
  if (helperBusy) return;   // the box stays focusable; the running action re-renders it
  helperBusy = true;
  try {
    renderHelper(await invoke<HelperStatus>(cmd, args));
  } catch (e) {
    setMessage("settings-message", String(e), true);
  } finally {
    helperBusy = false;
    void refreshHelper();
  }
}

async function openHelperSettings(pane: string): Promise<void> {
  try {
    await invoke("helper_open_settings", { pane });
  } catch (e) {
    setMessage("settings-message", String(e), true);
  }
}

// ---------------------------------------------------------------- settings dialog

async function openSettings(): Promise<void> {
  setMessage("settings-message", "");
  $<HTMLDialogElement>("settings-dialog").showModal();
  $("settings-title").setAttribute("tabindex", "-1");
  $("settings-title").focus();
  if (isMac) {
    window.clearInterval(helperTimer);
    helperTimer = window.setInterval(() => void refreshHelper(), 3000);
    void refreshHelper();
  }
  await refreshOverview();
}

function closeSettings(): void {
  window.clearInterval(helperTimer);
  $<HTMLDialogElement>("settings-dialog").close();
  $("settings-open").focus();
}

async function pair(): Promise<void> {
  try {
    const secs = await invoke<number>("open_pairing_window");
    setMessage("settings-message", `Pairing is open for ${Math.round(secs / 60)} minutes. On the new computer, open Bluetooth settings and connect to "FootPedal".`);
    void refreshOverview();
  } catch (e) {
    setMessage("settings-message", String(e), true);
  }
}

async function forgetComputers(): Promise<void> {
  const ok = await confirmAction("Forget all Bluetooth computers?",
    "The FootPedal will forget every computer it is paired with over Bluetooth. To use Bluetooth again, remove \"FootPedal\" from each computer's Bluetooth settings and pair it again. Pedal settings are not affected.",
    "Forget computers");
  $("bonds-button").focus();
  if (!ok) return setMessage("settings-message", "Nothing changed.");
  try {
    await invoke("clear_bluetooth_pairings");
    setMessage("settings-message", "Bluetooth pairings are cleared on the FootPedal.");
  } catch (e) {
    setMessage("settings-message", `Nothing changed. ${String(e)}`, true);
  }
}

function applyPrefs(): void {
  const size = localStorage.getItem("textSize") ?? "100";
  const contrast = localStorage.getItem("highContrast") === "1";
  const root = document.documentElement;
  root.classList.remove("size-125", "size-150");
  if (size !== "100") root.classList.add(`size-${size}`);
  root.classList.toggle("high-contrast", contrast);
  $<HTMLInputElement>(`size-${size}`).checked = true;
  $<HTMLInputElement>("pref-contrast").checked = contrast;
}

// ---------------------------------------------------------------- start

async function start(): Promise<void> {
  applyPrefs();
  document.querySelectorAll<HTMLInputElement>('input[name="text-size"]').forEach((r) =>
    r.addEventListener("change", () => { localStorage.setItem("textSize", r.value); applyPrefs(); }));
  $<HTMLInputElement>("pref-contrast").addEventListener("change", (e) => {
    localStorage.setItem("highContrast", (e.target as HTMLInputElement).checked ? "1" : "0");
    applyPrefs();
  });

  $("assign-kind").addEventListener("change", syncAssignVisibility);
  $("assign-form").addEventListener("submit", applyAssign);
  $("assign-cancel").addEventListener("click", closeAssign);
  $("assign-dialog").addEventListener("cancel", (e) => { e.preventDefault(); if (!recording) closeAssign(); });
  $("assign-record").addEventListener("click", startRecording);

  $("save-button").addEventListener("click", () => void save());
  $("undo-button").addEventListener("click", undo);
  $("reset-button").addEventListener("click", () => void reset());
  $("history-clear").addEventListener("click", () => {
    inputLog = [];
    renderHistory();
    announce("Recent input cleared.");
    $("history-clear").focus();
  });

  $("settings-open").addEventListener("click", () => void openSettings());
  $("settings-close").addEventListener("click", closeSettings);
  $("settings-dialog").addEventListener("cancel", (e) => { e.preventDefault(); closeSettings(); });
  $("pair-button").addEventListener("click", () => void pair());
  $("bonds-button").addEventListener("click", () => void forgetComputers());
  $<HTMLInputElement>("helper-enabled").addEventListener("change", (e) =>
    void helperAction("helper_set_enabled", { on: (e.target as HTMLInputElement).checked }));
  $("helper-ask").addEventListener("click", () => void helperAction("helper_request_permissions"));
  $("helper-open-input").addEventListener("click", () => void openHelperSettings("input-monitoring"));
  $("helper-open-access").addEventListener("click", () => void openHelperSettings("accessibility"));
  window.addEventListener("focus", () => {
    if ($<HTMLDialogElement>("settings-dialog").open) void refreshHelper();
  });

  try {
    catalog = await invoke<Catalog>("key_catalog");
  } catch {
    catalog = { keys: [], modifiers: [["Ctrl", 1], ["Shift", 2], ["Alt / Option", 4], ["Cmd / Windows", 8]] };
  }
  fillSelects();
  renderHistory();
  // Show the pedals straight away; a FootPedal's own settings replace these when it connects.
  saved = lastKnownConfig();
  draft = clone(saved);
  renderAssignments();
  await connect();
  void poll();
}

void start();
