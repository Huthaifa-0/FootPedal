// FootPedal settings UI. Plain TypeScript over semantic HTML; talks to the
// Rust backend through Tauri commands (window.__TAURI__ with withGlobalTauri).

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
  port: string; firmware: string; protocol: number; transport: string; usb_connected: boolean;
  bluetooth: string; settings: string; battery: number | null;
}
interface KeyChoice { group: string; name: string; usage: number; }
interface Catalog { keys: KeyChoice[]; modifiers: [string, number][]; }

// Classic script (no imports/exports), so this global declaration applies.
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

const PAGES: Record<string, string> = { device: "Device", pedals: "Pedals", test: "Test pedals", settings: "Settings" };
const MOUSE = [["Left button", 0x01], ["Right button", 0x02], ["Middle button", 0x04], ["Back button", 0x08], ["Forward button", 0x10]] as const;
const DIRECTIONS = [["Down", "v", -1], ["Up", "v", 1], ["Left", "h", -1], ["Right", "h", 1]] as const;

let catalog: Catalog = { keys: [], modifiers: [] };
let saved: PedalView[] | null = null;     // what the FootPedal has
let currentPage = "device";
let testTimer: number | undefined;
let lastPressed: boolean[] = [false, false, false];

// ---------------------------------------------------------------- navigation

function showPage(page: string, moveFocus = true): void {
  currentPage = page;
  for (const id of Object.keys(PAGES)) $(`page-${id}`).hidden = id !== page;
  document.querySelectorAll<HTMLButtonElement>("nav [data-page]").forEach((b) => {
    if (b.dataset.page === page) b.setAttribute("aria-current", "page");
    else b.removeAttribute("aria-current");
  });
  document.title = `${PAGES[page]} – FootPedal settings`;
  if (moveFocus) $(`h-${page}`).focus();
  if (page === "test") startTest(); else stopTest();
  if (page === "device") void refreshOverview();
  if (page === "pedals" && !saved) void loadConfig();
}

// ---------------------------------------------------------------- connection

let lastConnectionText = "";
function setConnection(text: string): void {
  if (text === lastConnectionText) return;   // announce changes only
  lastConnectionText = text;
  $("connection-status").textContent = text;
}

async function refreshOverview(): Promise<void> {
  try {
    const o = await invoke<Overview>("overview");
    $("device-problem").hidden = true;
    $("device-facts").hidden = false;
    $("fact-transport").textContent = o.transport === "None" ? "Not sending to a computer right now" : o.transport;
    $("fact-usb").textContent = o.usb_connected ? "Connected" : "Not connected";
    $("fact-bluetooth").textContent = o.bluetooth;
    $("fact-settings").textContent = o.settings;
    $("fact-battery").textContent = o.battery === null ? "Not reported by this FootPedal" : `${o.battery}%`;
    $("fact-firmware").textContent = o.firmware;
    $("settings-firmware").textContent = o.firmware;
    $("settings-protocol").textContent = `Version ${o.protocol}`;
    setConnection(`Connected by USB · firmware ${o.firmware}`);
  } catch (e) {
    $("device-facts").hidden = true;
    $("device-problem").hidden = false;
    $("device-problem-text").textContent = String(e);
    setConnection("FootPedal not connected");
  }
}

// ---------------------------------------------------------------- pedal editors

function el<K extends keyof HTMLElementTagNameMap>(tag: K, props: Partial<HTMLElementTagNameMap[K]> = {}, ...kids: (Node | string)[]): HTMLElementTagNameMap[K] {
  const e = document.createElement(tag);
  Object.assign(e, props);
  for (const k of kids) e.append(k);
  return e;
}

function labelled(id: string, label: string, control: HTMLElement): HTMLElement {
  control.id = id;
  return el("div", { className: "field" }, el("label", { htmlFor: id, textContent: label }), control);
}

function buildEditor(n: number): HTMLElement {
  const p = `p${n}`;
  const fs = el("fieldset", { id: `${p}-fieldset` });
  fs.append(el("legend", { textContent: `Pedal ${n}` }));
  fs.append(el("p", { className: "current", id: `${p}-current` }));

  const enabled = el("input", { type: "checkbox", id: `${p}-enabled` });
  fs.append(el("div", { className: "check" }, enabled, el("label", { htmlFor: `${p}-enabled`, textContent: `Pedal ${n} is on` })));

  const kind = el("select");
  for (const [v, t] of [["key", "Press a key or shortcut"], ["mouse", "Press a mouse button"], ["scroll", "Scroll"], ["none", "Nothing"]]) {
    kind.append(el("option", { value: v, textContent: t }));
  }
  fs.append(labelled(`${p}-kind`, `What pedal ${n} does`, kind));

  // Keyboard
  const keyGroup = el("fieldset", { id: `${p}-keygroup` });
  keyGroup.append(el("legend", { textContent: "Keys to hold down" }));
  const mods = el("div", { className: "modifiers" });
  for (const [name, bit] of catalog.modifiers) {
    const id = `${p}-mod-${bit}`;
    mods.append(el("div", { className: "check" }, el("input", { type: "checkbox", id, value: String(bit) }), el("label", { htmlFor: id, textContent: name })));
  }
  keyGroup.append(mods);
  const key = el("select");
  key.append(el("option", { value: "0", textContent: "No other key (only the keys ticked above)" }));
  let group: HTMLOptGroupElement | null = null;
  for (const k of catalog.keys) {
    if (!group || group.label !== k.group) {
      group = el("optgroup", { label: k.group });
      key.append(group);
    }
    group.append(el("option", { value: String(k.usage), textContent: k.name }));
  }
  keyGroup.append(labelled(`${p}-key`, "Key", key));
  const rec = el("button", { type: "button", id: `${p}-record`, textContent: "Record a shortcut instead" });
  keyGroup.append(el("div", { className: "actions" }, rec));
  keyGroup.append(el("p", { className: "hint", id: `${p}-record-hint`, textContent: "Recording is optional. Shortcuts the computer keeps for itself, such as Cmd+Q or Alt+Tab, must be chosen from the lists." }));
  fs.append(keyGroup);

  // Mouse
  const mouse = el("select");
  for (const [t, v] of MOUSE) mouse.append(el("option", { value: String(v), textContent: t }));
  const mouseWrap = labelled(`${p}-mouse`, "Mouse button", mouse);
  mouseWrap.id = `${p}-mousegroup`;
  fs.append(mouseWrap);

  // Scroll
  const scrollGroup = el("fieldset", { id: `${p}-scrollgroup` });
  scrollGroup.append(el("legend", { textContent: "Scrolling" }));
  const dir = el("select");
  for (const [t] of DIRECTIONS) dir.append(el("option", { value: t, textContent: t }));
  const amount = el("select");
  for (let i = 1; i <= 10; i++) amount.append(el("option", { value: String(i), textContent: `${i} ${i === 1 ? "step" : "steps"}` }));
  scrollGroup.append(labelled(`${p}-dir`, "Direction", dir), labelled(`${p}-amount`, "Amount each time the pedal is pressed", amount));
  fs.append(scrollGroup);

  fs.append(el("p", { className: "error-text", id: `${p}-error`, hidden: true }));

  kind.addEventListener("change", () => { syncVisibility(n); markDirty(); });
  fs.addEventListener("change", markDirty);
  rec.addEventListener("click", () => startRecording(n));
  return fs;
}

function syncVisibility(n: number): void {
  const kind = $<HTMLSelectElement>(`p${n}-kind`).value;
  $(`p${n}-keygroup`).hidden = kind !== "key";
  $(`p${n}-mousegroup`).hidden = kind !== "mouse";
  $(`p${n}-scrollgroup`).hidden = kind !== "scroll";
}

function fillEditor(n: number, v: PedalView): void {
  const p = `p${n}`;
  $(`${p}-current`).textContent = `Saved on the FootPedal: ${v.description}${v.enabled ? "" : " (turned off)"}`;
  $<HTMLInputElement>(`${p}-enabled`).checked = v.enabled;
  $<HTMLSelectElement>(`${p}-kind`).value = v.kind === "unknown" ? "none" : v.kind;
  for (const [, bit] of catalog.modifiers) $<HTMLInputElement>(`${p}-mod-${bit}`).checked = (v.modifiers & bit) !== 0;
  $<HTMLSelectElement>(`${p}-key`).value = String(v.key);
  $<HTMLSelectElement>(`${p}-mouse`).value = String(v.button || 1);
  const d = DIRECTIONS.find(([, axis, sign]) => (axis === "v" ? v.vertical : v.horizontal) * sign > 0) ?? DIRECTIONS[0];
  $<HTMLSelectElement>(`${p}-dir`).value = d[0];
  $<HTMLSelectElement>(`${p}-amount`).value = String(Math.max(1, Math.abs(v.vertical || v.horizontal || 1)));
  syncVisibility(n);
  clearError(n);
}

function readEditor(n: number): PedalView {
  const p = `p${n}`;
  const kind = $<HTMLSelectElement>(`${p}-kind`).value as PedalView["kind"];
  let modifiers = 0;
  for (const [, bit] of catalog.modifiers) if ($<HTMLInputElement>(`${p}-mod-${bit}`).checked) modifiers |= bit;
  const [, axis, sign] = DIRECTIONS.find(([t]) => t === $<HTMLSelectElement>(`${p}-dir`).value) ?? DIRECTIONS[0];
  const amount = Number($<HTMLSelectElement>(`${p}-amount`).value) * sign;
  return {
    enabled: $<HTMLInputElement>(`${p}-enabled`).checked,
    kind,
    modifiers: kind === "key" ? modifiers : 0,
    key: kind === "key" ? Number($<HTMLSelectElement>(`${p}-key`).value) : 0,
    button: kind === "mouse" ? Number($<HTMLSelectElement>(`${p}-mouse`).value) : 0,
    vertical: kind === "scroll" && axis === "v" ? amount : 0,
    horizontal: kind === "scroll" && axis === "h" ? amount : 0,
    description: "",
  };
}

function same(a: PedalView, b: PedalView): boolean {
  if (a.enabled !== b.enabled || a.kind !== b.kind) return false;
  if (a.kind === "key") return a.modifiers === b.modifiers && a.key === b.key;
  if (a.kind === "mouse") return a.button === b.button;
  if (a.kind === "scroll") return a.vertical === b.vertical && a.horizontal === b.horizontal;
  return true;
}

function isDirty(): boolean {
  if (!saved) return false;
  return [1, 2, 3].some((n) => !same(readEditor(n), saved![n - 1]));
}

function markDirty(): void {
  $("unsaved-notice").hidden = !isDirty();
}

function setError(n: number, text: string, control: string): void {
  const err = $(`p${n}-error`);
  err.textContent = text;
  err.hidden = false;
  const c = $(`p${n}-${control}`);
  c.setAttribute("aria-invalid", "true");
  c.setAttribute("aria-describedby", `p${n}-error`);
}

function clearError(n: number): void {
  $(`p${n}-error`).hidden = true;
  for (const c of ["kind", "key"]) {
    $(`p${n}-${c}`).removeAttribute("aria-invalid");
    $(`p${n}-${c}`).removeAttribute("aria-describedby");
  }
}

function setMessage(id: string, text: string, isError = false): void {
  const m = $(id);
  m.textContent = text;
  m.classList.toggle("error", isError);
}

async function loadConfig(): Promise<void> {
  setMessage("pedals-message", "Reading the pedal settings from the FootPedal…");
  try {
    const c = await invoke<ConfigView>("get_config");
    saved = c.pedals;
    c.pedals.forEach((v, i) => fillEditor(i + 1, v));
    markDirty();
    setMessage("pedals-message", "");
  } catch (e) {
    setMessage("pedals-message", String(e), true);
  }
}

async function save(ev: Event): Promise<void> {
  ev.preventDefault();
  const pedals = [1, 2, 3].map(readEditor);
  let firstBad: HTMLElement | null = null;
  pedals.forEach((v, i) => {
    clearError(i + 1);
    if (v.kind === "key" && v.key === 0 && v.modifiers === 0) {
      setError(i + 1, `Pedal ${i + 1}: choose a key, or tick at least one of the keys to hold down.`, "key");
      firstBad ??= $(`p${i + 1}-key`);
    }
  });
  if (firstBad) {
    setMessage("pedals-message", "Not saved. Please fix the problem shown below the pedal.", true);
    (firstBad as HTMLElement).focus();
    return;
  }
  const button = $<HTMLButtonElement>("pedals-save");
  button.disabled = true;
  setMessage("pedals-message", "Saving to the FootPedal…");
  try {
    const c = await invoke<ConfigView>("save_config", { pedals });
    saved = c.pedals;
    c.pedals.forEach((v, i) => fillEditor(i + 1, v));
    markDirty();
    setMessage("pedals-message", "Saved. The FootPedal uses the new settings now, and keeps them when unplugged.");
  } catch (e) {
    setMessage("pedals-message", `Not saved. ${String(e)} Your previous settings are still on the FootPedal.`, true);
  } finally {
    button.disabled = false;
  }
}

function undo(): void {
  if (!saved) return;
  saved.forEach((v, i) => fillEditor(i + 1, v));
  markDirty();
  setMessage("pedals-message", "Changes undone. The editor shows what is saved on the FootPedal.");
}

// ---------------------------------------------------------------- shortcut recording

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

let recording: number | null = null;
function startRecording(n: number): void {
  recording = n;
  const b = $<HTMLButtonElement>(`p${n}-record`);
  b.textContent = "Recording… press the shortcut now (Escape cancels)";
  b.setAttribute("aria-pressed", "true");
  setMessage("pedals-message", `Recording for pedal ${n}. Press the keys of the shortcut together, or Escape to cancel.`);
}

function stopRecording(text: string): void {
  if (recording === null) return;
  const b = $<HTMLButtonElement>(`p${recording}-record`);
  b.textContent = "Record a shortcut instead";
  b.removeAttribute("aria-pressed");
  recording = null;
  setMessage("pedals-message", text);
}

document.addEventListener("keydown", (e) => {
  if (recording === null) return;
  e.preventDefault();
  e.stopPropagation();
  if (e.code === "Escape") return stopRecording("Recording cancelled. Nothing changed.");
  if (["ShiftLeft", "ShiftRight", "ControlLeft", "ControlRight", "AltLeft", "AltRight", "MetaLeft", "MetaRight"].includes(e.code)) return;
  const usage = usageForCode(e.code);
  const n = recording;
  if (usage === undefined) return stopRecording("That key can't be used. Choose a key from the list instead.");
  $<HTMLSelectElement>(`p${n}-kind`).value = "key";
  const mods: [boolean, number][] = [[e.ctrlKey, 0x01], [e.shiftKey, 0x02], [e.altKey, 0x04], [e.metaKey, 0x08]];
  for (const [on, bit] of mods) $<HTMLInputElement>(`p${n}-mod-${bit}`).checked = on;
  $<HTMLSelectElement>(`p${n}-key`).value = String(usage);
  syncVisibility(n);
  markDirty();
  const names = mods.filter(([on]) => on).map(([, bit]) => catalog.modifiers.find(([, b]) => b === bit)?.[0]);
  const keyName = catalog.keys.find((k) => k.usage === usage)?.name;
  stopRecording(`Recorded for pedal ${n}: ${[...names, keyName].join(" + ")}. Choose Save to device to keep it.`);
  $(`p${n}-record`).focus();
}, true);

// ---------------------------------------------------------------- pedal test

function startTest(): void {
  stopTest();
  const tick = async () => {
    try {
      const pressed = await invoke<boolean[]>("pedal_state");
      setMessage("test-message", "");
      pressed.forEach((on, i) => {
        if (on === lastPressed[i]) return;
        const li = $(`state-${i + 1}`);
        li.classList.toggle("pressed", on);
        li.querySelector("strong")!.textContent = on ? "Pressed" : "Released";
        $("test-announce").textContent = `Pedal ${i + 1} ${on ? "pressed" : "released"}`;
      });
      lastPressed = pressed;
    } catch (e) {
      setMessage("test-message", String(e), true);
    }
    if (currentPage === "test") testTimer = window.setTimeout(tick, 150);
  };
  void tick();
}

function stopTest(): void {
  if (testTimer !== undefined) window.clearTimeout(testTimer);
  testTimer = undefined;
}

// ---------------------------------------------------------------- settings

function confirmAction(title: string, text: string, ok: string): Promise<boolean> {
  const dlg = $<HTMLDialogElement>("confirm-dialog");
  $("confirm-title").textContent = title;
  $("confirm-text").textContent = text;
  $("confirm-ok").textContent = ok;
  return new Promise((resolve) => {
    const done = (v: boolean) => { dlg.close(); resolve(v); };
    $("confirm-ok").onclick = () => done(true);
    $("confirm-cancel").onclick = () => done(false);
    dlg.oncancel = (e) => { e.preventDefault(); done(false); };   // Escape
    dlg.showModal();
    $("confirm-cancel").focus();   // the safe choice has focus first
  });
}

async function resetDefaults(): Promise<void> {
  const invoker = $("reset-button");
  const ok = await confirmAction("Restore the default pedal actions?",
    "All three pedals go back to: pedal 1 Shift, pedal 2 Ctrl, pedal 3 Alt (Option). Your current pedal settings will be replaced. Bluetooth pairings are not affected.",
    "Restore defaults");
  invoker.focus();
  if (!ok) return setMessage("settings-message", "Nothing changed.");
  try {
    const c = await invoke<ConfigView>("reset_defaults");
    saved = c.pedals;
    c.pedals.forEach((v, i) => fillEditor(i + 1, v));
    setMessage("settings-message", "The default pedal actions are restored on the FootPedal.");
  } catch (e) {
    setMessage("settings-message", `Nothing changed. ${String(e)}`, true);
  }
}

async function clearPairings(): Promise<void> {
  const invoker = $("bonds-button");
  const ok = await confirmAction("Forget all Bluetooth computers?",
    "The FootPedal will forget every computer it is paired with over Bluetooth. To use Bluetooth again, remove \"FootPedal\" from each computer's Bluetooth settings and pair it again. Pedal settings are not affected.",
    "Forget Bluetooth computers");
  invoker.focus();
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
  ($<HTMLInputElement>(`size-${size}`)).checked = true;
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

  document.querySelectorAll<HTMLButtonElement>("nav [data-page]").forEach((b) =>
    b.addEventListener("click", () => showPage(b.dataset.page!)));
  $("device-refresh").addEventListener("click", () => void refreshOverview().then(() => setConnection(lastConnectionText)));
  $("device-to-pedals").addEventListener("click", () => showPage("pedals"));
  $("pedals-form").addEventListener("submit", (e) => void save(e));
  $("pedals-undo").addEventListener("click", undo);
  $("reset-button").addEventListener("click", () => void resetDefaults());
  $("bonds-button").addEventListener("click", () => void clearPairings());

  try {
    catalog = await invoke<Catalog>("key_catalog");
  } catch {
    catalog = { keys: [], modifiers: [["Ctrl", 1], ["Shift", 2], ["Alt / Option", 4], ["Cmd / Windows", 8]] };
  }
  const editors = $("pedal-editors");
  for (const n of [1, 2, 3]) editors.append(buildEditor(n));
  showPage("device", false);
}

void start();
