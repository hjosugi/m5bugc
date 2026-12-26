"use strict";

const byId = id => document.getElementById(id);
const buttons = [...document.querySelectorAll("[data-cmd]")];
const labels = {idle: "停止", forward: "前進", back: "後退", left: "左", right: "右", spin: "旋回"};
const keys = {
  KeyW: "forward", ArrowUp: "forward", KeyS: "back", ArrowDown: "back",
  KeyA: "left", ArrowLeft: "left", KeyD: "right", ArrowRight: "right",
  KeyQ: "spin-q", KeyE: "spin-e", Space: "stop", Escape: "stop", KeyX: "stop"
};
let nonce = "", sending = false, generation = 0, controlling = false;

function mode(p) {
  if (!p.usb) return ["USB 応答なし", "Cardputer を USB で接続し、ControlPad を起動してください。他の USB 操作ツールは終了します。"];
  if (!p.radio || !p.link) return ["Stick から返信なし", "Stick の電源を入れて、うりぼっとの画面を確認してください。"];
  if (!p.base) return ["台座から応答なし", "BugC2 の電源と Stick の差し込みを確認してください。"];
  if (!p.motors) return ["確認版", "モーターへの出力が無効です。"];
  if (p.input !== "idle" || (p.stop && !p.lock_ack)) return ["手元の入力を確認", "Cardputer のキーを離し、スティックを中央に戻してください。"];
  if (!p.remote) return [p.lock_ack ? "停止を確認しました" : "走行許可待ち",
    "Stick の表示を確認。Auto なら A を短く押し、Remote と Pad OK が出たら前面の A を 1 秒長押しします。"];
  if (!p.guide) return ["Cardputer で操縦中", "PC で操作するには Cardputer の G を 1 回押してください。"];
  return ["PC 操作中", "方向ボタンを押して一歩ずつ動かします。停止すると再び走行許可が必要です。"];
}

function render(p) {
  const [title, hint] = mode(p);
  nonce = p.nonce || "";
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
  if (!p.guide && p.usb) controlling = false;
}

function message(text, warn) {
  byId("result").textContent = text;
  byId("result").classList.toggle("warn", warn);
}

async function observe() {
  const stamp = generation;
  if (!document.hidden && !sending) {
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

async function command(action) {
  const stop = action === "stop";
  if (!stop && (sending || !nonce || document.hidden)) return;
  const stamp = ++generation;
  const token = nonce;
  nonce = "";
  sending = true;
  if (!stop) controlling = true;
  for (const b of buttons) if (b.dataset.cmd !== "stop") b.disabled = true;
  try {
    const res = await fetch("/api/" + action, {
      method: "POST", keepalive: stop, signal: AbortSignal.timeout(900),
      headers: {"X-Uribotto": "console", "X-Step": token}
    });
    const data = await res.json();
    if (stamp !== generation) return;
    if (res.ok && stop) controlling = false;
    message(res.ok ? data.message : (data.error || "応答を確認できません。Stick の B で停止してください。"), !res.ok);
  } catch {
    if (stamp === generation) message("応答なし。Stick 側面の B で停止してください。", true);
  } finally {
    if (stamp === generation) sending = false;
  }
}

for (const button of buttons) button.addEventListener("click", () => command(button.dataset.cmd));
document.addEventListener("keydown", e => {
  if (e.altKey || e.ctrlKey || e.metaKey || e.isComposing) return;
  const action = keys[e.code];
  if (action) e.preventDefault();
  if (e.repeat) {
    if (e.code === "Enter") e.preventDefault();
    return;
  }
  if (action) command(action);
});
function leave() {
  nonce = "";
  if (controlling) {
    controlling = false;
    command("stop");
  }
}
window.addEventListener("blur", leave);
window.addEventListener("pagehide", leave);
document.addEventListener("visibilitychange", () => { if (document.hidden) leave(); });
observe();
