"use strict";

const byId = id => document.getElementById(id);
const shots = [
  ["portrait", "脸颊", "49% 44%"],
  ["wide", "全景", "45% 42%"],
  ["ear", "耳尖", "49% 34%"],
];
const passes = [
  ["mesh", "底模", "M5 26L10 10L24 6L34 19L26 33L5 26ZM5 26L22 22L10 10M22 22L24 6M22 22L26 33M22 22L34 19",
   "左侧显示 Blender 网格。对照眼眶、耳缘和鼻尖，可以看到长度遮罩如何为五官留出空间。"],
  ["guides", "引导丝", "M4 33Q15 23 15 6M16 33Q24 23 24 7M27 33Q34 25 34 12M9 19h6M20 19h6M30 20h6",
   "全身共有 2,560 条引导丝。每条由两节组成，毛根固定，中点和毛尖随风、触摸与部件运动而弯曲。"],
  ["tangent", "梳向", "M5 30Q12 17 16 5L9 10M16 5L17 13M15 33Q25 21 26 8L20 13M26 8L29 16M25 34Q34 26 35 16L29 20",
   "红、绿、蓝分别表示世界空间切线的三个分量。沿着脸颊往外看，观察毛流从鼻梁到两侧的转折。"],
  ["base", "固有色", "M7 10L25 5L33 26L15 33ZM11 20L28 15M15 27L31 22M8 14L26 9",
   "左侧保留根梢颜色和每根毛的色差。浅色眉斑、深色眼圈和尾环来自网格上的顶点颜色。"],
  ["matte", "漫反射", "M5 28Q5 12 19 12Q33 12 33 28ZM19 4V8M8 5L11 9M30 5L27 9M11 27L19 15M17 27L24 17M24 27L28 21",
   "左侧保留环绕漫反射和根部压暗。右侧加入两组沿毛干偏移的高光与背光透射，适合在耳尖观察。"],
];
const state = {shot: 0, pass: 0, zoom: false};
const viewport = byId("viewport");
const split = byId("split");

function buttons(group, entries, key, content) {
  entries.forEach((entry,i) => {
    const button = document.createElement("button");
    button.type = "button";
    button.innerHTML = content(entry);
    button.addEventListener("click", () => {
      state[key] = i;
      apply();
    });
    byId(group).append(button);
  });
}
function apply() {
  const [view, label, focus] = shots[state.shot];
  const [layer, name, , detail] = passes[state.pass];
  for (const [group, index] of [["passes",state.pass],["shots",state.shot]]) {
    Array.from(byId(group).children).forEach((button, i) => button.setAttribute("aria-pressed",String(i === index)));
  }
  const path = "media/" + view + "-";
  byId("source").src = path + layer + ".png";
  byId("final").src = path + "final.png";
  byId("source").alt = label + "，" + name;
  byId("open").href = byId("final").src;
  byId("leftName").textContent = name;
  byId("explain").textContent = detail;
  viewport.style.setProperty("--focus", focus);
  position();
}
function position() {
  const n = Number(split.value);
  viewport.style.setProperty("--seam", n + "%");
  byId("leftName").hidden = n < 23;
  viewport.querySelector(".right").hidden = n > 76;
  split.setAttribute("aria-valuetext", passes[state.pass][1] + "占 " + n + "%");
}
function zoom() {
  state.zoom = !state.zoom;
  viewport.style.setProperty("--scale",state.zoom ? 2 : 1);
  byId("zoom").textContent = state.zoom ? "还原" : "放大 2 倍";
  byId("zoom").setAttribute("aria-pressed",String(state.zoom));
}
buttons("passes",passes,"pass",entry => '<svg viewBox="0 0 40 40" aria-hidden="true"><path d="'+entry[2]+'"/></svg>'+entry[1]);
buttons("shots",shots,"shot",entry => '<img alt="" src="media/'+entry[0]+'-final.png">'+entry[1]);
split.addEventListener("input",position);
window.addEventListener("pageshow",position);
byId("zoom").addEventListener("click",zoom);
const frame = byId("frame");
const full = byId("full");
const large = byId("large");
let nativeFull = !!(document.fullscreenEnabled && frame.requestFullscreen);
function updateSize() {
  full.textContent = large.open ? "关闭大图" : document.fullscreenElement ? "退出全屏" : nativeFull ? "全屏" : "大图";
  full.setAttribute("aria-pressed", String(large.open || !!document.fullscreenElement));
}
full.hidden = !nativeFull && !large.showModal;
full.addEventListener("click",async () => {
  if (large.open) return large.close();
  if (document.fullscreenElement) return document.exitFullscreen();
  if (nativeFull) {
    try {
      await frame.requestFullscreen();
      return;
    } catch {
      // Embedded browsers can expose the API but decline the request.
      nativeFull = false;
    }
  }
  if (!large.showModal) {
    full.hidden = true;
    return;
  }
  large.append(frame);
  large.showModal();
  updateSize();
});
large.addEventListener("close",() => {
  large.before(frame);
  updateSize();
  full.focus({preventScroll:true});
});
document.addEventListener("fullscreenchange",updateSize);
updateSize();
viewport.addEventListener("dblclick",zoom);
viewport.addEventListener("pointermove", ev => {
  if (!state.zoom || ev.buttons || ev.pointerType === "touch") return;
  const box = viewport.getBoundingClientRect();
  viewport.style.setProperty("--focus", (ev.clientX-box.left)*100/box.width+"% "+(ev.clientY-box.top)*100/box.height+"%");
});
apply();
if (window.measurements) {
  byId("setup").textContent = window.measurements.setup;
  byId("angles").textContent = window.measurements.angles;
  byId("dense").textContent = window.measurements.dense;
  byId("windowStats").textContent = window.measurements.window;
  byId("middleWindow").textContent = window.measurements.middleWindow;
  byId("highWindow").textContent = window.measurements.highWindow;
  byId("tour").textContent = window.measurements.tour;
  byId("sustained").textContent = window.measurements.sustained;
  byId("outliers").textContent = window.measurements.outliers;
  byId("kit").textContent = window.measurements.kit;
  byId("edgeStats").textContent = window.measurements.edge;
  const times = byId("motion").querySelectorAll("[data-time]");
  function showResponse(time) {
    for (const button of times) button.setAttribute("aria-pressed", String(button.dataset.time === time));
    for (const link of byId("motion").querySelectorAll("[data-group]")) {
      const file = "motion/" + link.dataset.group + "-" + time + ".png";
      link.href = file;
      link.querySelector("img").src = file;
    }
    byId("motionStats").textContent = window.measurements.motion[time];
  }
  for (const button of times) button.addEventListener("click", () => showResponse(button.dataset.time));
  showResponse("during");
  for (const [key, rows] of [["timing", window.measurements.rows],["passTiming", window.measurements.breakdown]]) {
    for (const row of rows) {
      const tr = byId(key).insertRow();
      row.forEach(value => { tr.insertCell().textContent = value; });
    }
  }
} else {
  document.querySelector("footer").hidden = true;
}
