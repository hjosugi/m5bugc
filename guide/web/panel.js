"use strict";

const byId = id => document.getElementById(id);
const buttons = [...document.querySelectorAll("[data-cmd]")];
const labels = {idle: "停止", forward: "前進", back: "後退", left: "左", right: "右", spin: "旋回"};
const keys = {
  KeyW: "forward", ArrowUp: "forward", KeyS: "back", ArrowDown: "back",
  KeyA: "left", ArrowLeft: "left", KeyD: "right", ArrowRight: "right",
  KeyQ: "spin-q", KeyE: "spin-e", Space: "stop", Escape: "stop", KeyX: "stop"
};
let nonce = "", sending = false, generation = 0, active = null;

function mode(p) {
  if (!p.usb) return ["USB 応答なし", "Cardputer を USB で接続し、ControlPad を起動してください。他の USB 操作ツールは終了します。"];
  if (!p.radio || !p.link) return ["Stick から返信なし", "Stick の電源を入れて、うりぼっとの画面を確認してください。"];
  if (!p.base) return ["台座から応答なし", "BugC2 の電源と Stick の差し込みを確認してください。"];
  if (!p.motors) return ["確認版", "モーターへの出力が無効です。"];
  if ((!p.remote && p.input !== "idle") || (p.stop && !p.lock_ack)) return ["手元の入力を確認", "Cardputer のキーを離し、スティックを中央に戻してください。"];
  if (!p.remote) return [p.lock_ack ? "停止を確認しました" : "走行許可待ち",
    "Stick の表示を確認。Auto なら A を短く押し、Remote と Pad OK が出たら前面の A を 1 秒長押しします。"];
  if (!p.guide) return ["Cardputer で操縦中", "PC で操作するには Cardputer の G を 1 回押してください。"];
  return ["PC 操作中", "キーやボタンを離すと止まります。赤い停止ボタンを押すとロックします。"];
}

function render(p) {
  const [title, hint] = mode(p);
  nonce = p.continuous && p.nonce || "";
  byId("usb").textContent = p.usb ? "Cardputer USB 接続中" : "Cardputer USB 未接続";
  byId("usb").classList.toggle("connected", !!p.usb);
  document.querySelector(".monitor").classList.toggle("ready", !!(p.guide && p.remote && p.link));
  if (byId("mode").textContent !== title) {
    byId("mode").textContent = title;
    byId("help").textContent = hint;
  }
  byId("link").textContent = !p.usb ? "—" : p.link ? "接続中" : "返信なし";
  byId("base").textContent = !p.link ? "—" : p.base ? "応答あり" : "応答なし";
  byId("output").textContent = p.link ? labels[p.output] || "不明" : "—";
  for (const b of buttons) if (b.dataset.cmd !== "stop") b.disabled = !nonce;
  if (p.remote && !p.guide && p.dx != null && p.input !== "idle") {
    message("Cardputer の入力　X " + p.dx + "%　Y " + p.dy + "%", false);
  }
}

function message(text, warn) {
  byId("result").textContent = text;
  byId("result").classList.toggle("warn", warn);
}

async function observe() {
  const stamp = generation;
  if (!document.hidden && !sending && !active) {
    try {
      const res = await fetch("/api/status", {signal: AbortSignal.timeout(900)});
      const data = await res.json();
      if (stamp === generation && res.status !== 409) render(data);
    } catch {
      if (stamp === generation) render({});
    }
  }
  setTimeout(observe, 160);
}

async function post(action, token = "") {
  const res = await fetch("/api/" + action, {
    method: "POST", keepalive: !token, signal: AbortSignal.timeout(token ? 180 : 900),
    headers: {"X-Uribotto": "console", "X-Step": token, "X-Mode": "hold"}
  });
  const data = await res.json();
  if (!res.ok) throw Error(data.error || "操作できません");
  return data;
}

async function end(lock) {
  if (!active && !lock) return;
  const stamp = ++generation;
  active = null;
  nonce = "";
  sending = true;
  for (const b of buttons) {
    b.classList.remove("pressed");
    if (b.dataset.cmd !== "stop") b.disabled = true;
  }
  try {
    const answer = await post(lock ? "stop" : "release");
    if (stamp === generation) message(answer.message, false);
  } catch {
    if (stamp === generation) message("応答なし。Stick 側面の B で停止してください。", true);
  } finally {
    if (stamp === generation) sending = false;
  }
}

async function press(action, source) {
  if (action === "stop") return end(true);
  if (active || sending || !nonce || document.hidden) return;
  const stamp = ++generation;
  active = source;
  let token = nonce;
  nonce = "";
  const button = buttons.find(b => b.dataset.cmd === action);
  button.classList.add("pressed");
  message(button.querySelector("span").textContent + "　離すと停止", false);
  try {
    while (stamp === generation && active === source && !document.hidden) {
      const data = await post(action, token);
      if (stamp !== generation) return;
      if (!data.renew) throw Error("更新できません");
      token = data.renew;
      byId("output").textContent = labels[data.output] || "—";
      await new Promise(resolve => setTimeout(resolve, 55));
    }
  } catch {
    if (stamp === generation) await end(true);
  }
}

for (const b of buttons) {
  const action = b.dataset.cmd;
  b.addEventListener("pointerdown", e => {
    if (e.button !== 0) return;
    b.setPointerCapture(e.pointerId);
    press(action, e.pointerId);
  });
  for (const type of ["pointerup", "pointercancel", "lostpointercapture"]) {
    b.addEventListener(type, e => { if (active === e.pointerId) end(false); });
  }
  // Keyboard or assistive-technology click without a physical key-up.
  b.addEventListener("click", e => {
    if (e.detail || active || sending) return;
    press(action, "click");
    setTimeout(() => { if (active === "click") end(false); }, 110);
  });
}
document.addEventListener("keydown", e => {
  if (e.altKey || e.ctrlKey || e.metaKey || e.isComposing) return;
  const action = e.code === "Enter" ? e.target.dataset?.cmd : keys[e.code];
  if (!action) return;
  e.preventDefault();
  if (!e.repeat) press(action, e.code);
});
document.addEventListener("keyup", e => { if (active === e.code) end(false); });
function leave() {
  nonce = "";
  if (active) end(true);
}
window.addEventListener("blur", leave);
window.addEventListener("pagehide", leave);
document.addEventListener("visibilitychange", () => { if (document.hidden) leave(); });
observe();
