// 用法：node replay.js <錄製檔.json> [開始秒-結束秒]
// 離線重播：用錄下來的原始讀值與鏡頭動作量，套用和 index.html 相同的觸發邏輯，比較不同防誤觸設定
const fs = require('fs');
const file = process.argv[2];
const d = JSON.parse(fs.readFileSync(file, 'utf8'));
const raw = d.records.filter(r => !r.ev).map(r => ({ t: Date.parse(r.t), cm: r.cm }));
const real = d.records.filter(r => r.ev);
const thr = d.thr;
const mlog = d.mlog;   // [時間, 動作量, 鏡頭在線]

// 最近 win 毫秒內鏡頭是否看到超過門檻的動作
function motionRecent(t, win) {
  return mlog.filter(m => m[0] <= t && m[0] >= t - win && m[1] >= thr).length >= 2;
}

function run({ confirm, cam, max = 45, bg = [] }) {
  const min = 5, REARM_JUMP = 6, BG_TOL = 2.5;
  let armed = true, outCount = 2, pendingCm = null, lastInCm = null, lastTrigT = -1e9, pending = null;
  const ev = [];
  for (const { t, cm } of raw) {
    if (pending && t > pending.until) {   // 等鏡頭確認逾時
      ev.push({ t: pending.t, cm: pending.cm, ev: motionRecent(pending.until, 700 + 250) ? 'hit' : 'reject' });
      pending = null;
    }
    const inR = cm >= min && cm <= max && !bg.some(b => Math.abs(cm - b) <= BG_TOL);
    if (!inR) { pendingCm = null; lastInCm = null; if (++outCount >= 2) armed = true; continue; }
    outCount = 0;
    if (!armed && lastInCm !== null && cm < lastInCm - REARM_JUMP && t - lastTrigT > 200) armed = true;
    lastInCm = cm;
    if (!armed || pending) continue;
    if (confirm) { if (pendingCm === null || Math.abs(cm - pendingCm) > 4) { pendingCm = cm; continue; } }
    pendingCm = null;
    armed = false;
    lastTrigT = t;
    if (!cam || motionRecent(t, 700)) ev.push({ t, cm, ev: 'hit' });
    else pending = { t, cm, until: t + 250 };
  }
  return ev;
}

const t0 = raw[0].t;
const cnt = (e, k) => e.filter(x => x.ev === k).length;
const range = process.argv[3] ? process.argv[3].split('-').map(Number) : null;
const win = e => range ? e.filter(x => x.t >= t0 + range[0] * 1000 && x.t < t0 + range[1] * 1000) : e;
console.log(`檔案 ${file}：${((raw[raw.length - 1].t - t0) / 1000).toFixed(0)} 秒、${raw.length} 筆讀值、鏡頭動作超過門檻的取樣 ${mlog.filter(m => m[1] >= thr).length}/${mlog.length}` + (range ? `（只看 ${range[0]}–${range[1]} 秒）` : ''));
console.log(`網頁實際結果：發聲 ${cnt(win(real), 'hit')}、擋下 ${cnt(win(real), 'reject')}`);
for (const [name, cfg] of [
  ['無防護（不做連續確認、不用鏡頭）', { confirm: false, cam: false }],
  ['只有連續確認', { confirm: true, cam: false }],
  ['連續確認 + 鏡頭確認（網頁目前設定）', { confirm: true, cam: true }],
  ['連續確認 + 鏡頭確認 + 學習背景（45 cm）', { confirm: true, cam: true, bg: [45] }],
]) {
  const e = win(run(cfg));
  console.log(`  ${name.padEnd(28)} 發聲 ${String(cnt(e, 'hit')).padStart(3)}、擋下 ${String(cnt(e, 'reject')).padStart(3)}　發聲位置 ${e.filter(x => x.ev === 'hit').map(x => x.cm.toFixed(0)).join(',')}`);
}
