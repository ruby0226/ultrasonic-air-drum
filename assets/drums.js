// 兩個網頁共用的鼓聲：全部用 Web Audio 即時合成，不需要音檔
// 演奏工作台用它發出鼓聲；雲端曲庫用它在手機上播放錄好的曲子

// 由近到遠（演奏工作台：距離越近 → 編號越小）
const DRUMS = [
  { n: '大鼓',   c: '#ff6b6b', play: (s, o) => s.tone(o, 160, 45, 0.45, 1.2) },
  { n: '小鼓',   c: '#ffa94d', play: (s, o) => { s.noise(o, 'highpass', 1200, 0.8, 0.18); s.tone(o, 200, 120, 0.12, 0.5, 'triangle'); } },
  { n: '腳踏鈸', c: '#ffd43b', play: (s, o) => s.noise(o, 'highpass', 7000, 0.5, 0.06) },
  { n: '高音鼓', c: '#69db7c', play: (s, o) => s.tone(o, 260, 140, 0.32, 0.9) },
  { n: '落地鼓', c: '#4dabf7', play: (s, o) => s.tone(o, 130, 70, 0.5, 1.0) },
  { n: '銅鈸',   c: '#da77f2', play: (s, o) => { s.noise(o, 'highpass', 4500, 0.6, 1.3); s.noise(o, 'bandpass', 8000, 0.3, 0.8); } },
];

class DrumSynth {
  constructor(volume = 0.6) {
    this.actx = null;
    this.master = null;
    this.noiseBuf = null;
    this.volume = volume;
  }

  // 瀏覽器規定：要在使用者點擊後才能開始發聲，所以第一次點擊時呼叫
  init() {
    if (this.actx) { if (this.actx.state === 'suspended') this.actx.resume(); return this.actx; }
    this.actx = new AudioContext();
    this.master = this.actx.createGain();
    this.master.gain.value = this.volume;
    this.master.connect(this.actx.destination);
    this.noiseBuf = this.actx.createBuffer(1, this.actx.sampleRate, this.actx.sampleRate);
    const d = this.noiseBuf.getChannelData(0);
    for (let i = 0; i < d.length; i++) d[i] = Math.random() * 2 - 1;
    return this.actx;
  }

  get suspended() { return !this.actx || this.actx.state !== 'running'; }

  setVolume(v) {
    this.volume = v;
    if (this.master) this.master.gain.value = v;
  }

  noise(out, type, freq, vol, decay) {
    const t = this.actx.currentTime;
    const s = this.actx.createBufferSource(); s.buffer = this.noiseBuf;
    const f = this.actx.createBiquadFilter(); f.type = type; f.frequency.value = freq;
    const g = this.actx.createGain();
    g.gain.setValueAtTime(vol, t);
    g.gain.exponentialRampToValueAtTime(0.001, t + decay);
    s.connect(f).connect(g).connect(out);
    s.start(t); s.stop(t + decay + 0.05);
  }

  tone(out, f0, f1, decay, vol, type = 'sine') {
    const t = this.actx.currentTime;
    const o = this.actx.createOscillator(); o.type = type;
    const g = this.actx.createGain();
    o.frequency.setValueAtTime(f0, t);
    o.frequency.exponentialRampToValueAtTime(f1, t + decay * 0.6);
    g.gain.setValueAtTime(vol, t);
    g.gain.exponentialRampToValueAtTime(0.001, t + decay);
    o.connect(g).connect(out);
    o.start(t); o.stop(t + decay + 0.05);
  }

  // vel：力度 0~1
  play(i, vel = 0.85) {
    if (!DRUMS[i]) return;
    this.init();
    const bus = this.actx.createGain();
    bus.gain.value = vel;
    bus.connect(this.master);
    DRUMS[i].play(this, bus);
    setTimeout(() => bus.disconnect(), 2000);
  }
}
