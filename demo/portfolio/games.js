(function () {
  'use strict';

  const C = { bg: '#0D0D0D', amber: '#F8B000', green: '#3DDC97', pet: '#D97757', faint: '#4A3B22', dim: '#9D8255' };
  const names = ['目标探索', '念力接星', '星核迷宫', '念力弹射'];
  const labels = ['EXPLORER', 'STAR CATCH', 'STAR MAZE', 'TELEKINESIS'];
  const clamp = (v, min, max) => Math.max(min, Math.min(max, v));
  const distance = (a, b) => Math.hypot(a.x - b.x, a.y - b.y);

  function text(ctx, value, x, y, color, size, align) {
    ctx.fillStyle = color || C.amber;
    ctx.font = (size || 8) + 'px ui-monospace, SFMono-Regular, Menlo, monospace';
    ctx.textAlign = align || 'left';
    ctx.textBaseline = 'alphabetic';
    ctx.fillText(value, x, y);
  }
  function star(ctx, x, y, color, scale) {
    const s = scale || 1;
    ctx.fillStyle = color || C.amber;
    ctx.fillRect(Math.round(x - s), Math.round(y - 4 * s), 2 * s, 8 * s);
    ctx.fillRect(Math.round(x - 4 * s), Math.round(y - s), 8 * s, 2 * s);
    ctx.fillRect(Math.round(x - 2 * s), Math.round(y - 2 * s), 4 * s, 4 * s);
  }
  function pet(ctx, x, y, scale, time, excited) {
    ctx.save();
    ctx.translate(Math.round(x), Math.round(y + Math.sin(time * 2) * (excited ? 1.5 : .5)));
    ctx.scale(scale, scale);
    ctx.fillStyle = C.pet;
    ctx.fillRect(6, 0, 54, 39);
    ctx.fillRect(0, 13, 6, 13);
    ctx.fillRect(60, 13, 6, 13);
    [6, 18, 42, 54].forEach(x => ctx.fillRect(x, 39, 6, 13));
    ctx.fillStyle = '#140E0A';
    const blink = time % 4.8 > 4.65;
    ctx.fillRect(12, blink ? 17 : 13, 6, blink ? 2 : 6.5);
    ctx.fillRect(48, blink ? 17 : 13, 6, blink ? 2 : 6.5);
    ctx.restore();
  }

  class ThinCubeGames {
    constructor(onEvent) {
      this.onEvent = typeof onEvent === 'function' ? onEvent : function () {};
      this.reset();
    }
    reset() {
      this.index = 0;
      this.input = { x: 0, y: 0 };
      this.rounds = [
        { active: false, started: false, score: 0, dwell: 0, flash: 0, cursor: { x: 159, y: 76 }, target: 0 },
        { active: false, started: false, score: 0, time: 20, elapsed: 0, next: .4, stars: [], combo: 0, best: 0, flash: 0, seed: 0 },
        { active: false, started: false, score: 0, level: 0, ball: { x: 29, y: 101, vx: 0, vy: 0 }, done: false, flash: 0 },
        { active: false, started: false, score: 0, shots: 3, ball: null, trail: [], rings: this.makeRings(0), done: false, level: 0, flash: 0 }
      ];
    }
    makeRings(level) {
      return [{ x: 87, y: 63 }, { x: 150, y: 59 }, { x: 204, y: 86 }].map((p, i) => ({ x: p.x, y: p.y + (level % 3 - 1) * (i === 1 ? 6 : -3), hit: false }));
    }
    get state() {
      const r = this.rounds[this.index];
      let status = !r.started ? 'ready' : r.active ? 'playing' : 'paused';
      if ((this.index === 1 && r.time <= 0) || r.done) status = 'complete';
      return { index: this.index, name: names[this.index], active: r.active, score: r.score, status };
    }
    select(index) {
      this.pause();
      this.index = ((Number(index) || 0) % 4 + 4) % 4;
      this.pause();
      this.input = { x: 0, y: 0 };
      return this.state;
    }
    pause() {
      this.rounds[this.index].active = false;
      return this.state;
    }
    move(x, y) {
      this.input.x = clamp(Number(x) || 0, -1, 1);
      this.input.y = clamp(Number(y) || 0, -1, 1);
    }
    start() {
      const r = this.rounds[this.index];
      if (this.index === 1 && r.time <= 0) {
        Object.assign(r, { score: 0, time: 20, elapsed: 0, next: .4, stars: [], combo: 0, best: 0, seed: 0 });
      }
      if (this.index === 2 && r.done) {
        r.level = (r.level + 1) % 3;
        r.done = false;
        r.ball = { x: 29, y: 101, vx: 0, vy: 0 };
      }
      if (this.index === 3 && r.done) {
        if (r.score === 3) r.level++;
        Object.assign(r, { score: 0, shots: 3, ball: null, trail: [], rings: this.makeRings(r.level), done: false });
      }
      const first = !r.started;
      r.started = true;
      r.active = true;
      if (first) this.onEvent('开始' + names[this.index] + '，移动指针或使用方向键控制倾斜');
      return this.state;
    }
    action() {
      const r = this.rounds[this.index];
      if (!r.active || r.done) return this.start();
      if (this.index === 3 && !r.ball && r.shots > 0) {
        const aim = this.launchAim();
        r.ball = { x: 22, y: 105, vx: Math.cos(aim.angle) * aim.power, vy: Math.sin(aim.angle) * aim.power };
        r.shots--;
        r.trail = [];
        this.onEvent('念力发射 · 剩余 ' + r.shots + ' 发');
      }
      return this.state;
    }
    launchAim() {
      return { angle: -.88 + this.input.x * .4, power: 132 - this.input.y * 35 };
    }
    walls(level) {
      const patterns = [
        [{ x: 68, y: 43, w: 6, h: 43 }, { x: 139, y: 76, w: 6, h: 36 }],
        [{ x: 72, y: 72, w: 6, h: 40 }, { x: 138, y: 43, w: 6, h: 41 }, { x: 183, y: 89, w: 38, h: 5 }],
        [{ x: 63, y: 43, w: 6, h: 44 }, { x: 112, y: 82, w: 6, h: 30 }, { x: 161, y: 43, w: 6, h: 43 }]
      ];
      return patterns[level % 3];
    }
    update(dt) {
      dt = clamp(Number(dt) || 0, 0, .05);
      const r = this.rounds[this.index];
      r.flash = Math.max(0, r.flash - dt);
      if (!r.active) return;
      if (this.index === 0) this.updateExplore(r, dt);
      if (this.index === 1) this.updateCatch(r, dt);
      if (this.index === 2) this.updateMaze(r, dt);
      if (this.index === 3) this.updateLaunch(r, dt);
    }
    updateExplore(r, dt) {
      const targets = [{ x: 190, y: 62 }, { x: 126, y: 95 }, { x: 201, y: 100 }, { x: 131, y: 58 }];
      const target = targets[r.target];
      const desired = { x: 161 + this.input.x * 58, y: 78 + this.input.y * 29 };
      const ease = Math.min(1, dt * 13);
      r.cursor.x += (desired.x - r.cursor.x) * ease;
      r.cursor.y += (desired.y - r.cursor.y) * ease;
      r.dwell = distance(r.cursor, target) < 13 ? r.dwell + dt : Math.max(0, r.dwell - dt * 2);
      if (r.dwell > .85) {
        r.dwell = 0;
        r.flash = .8;
        r.score++;
        this.onEvent('扫描完成 · 发现' + ['芯片', '晶体', '轨道', '信号'][r.target]);
        r.target = (r.target + 1) % 4;
      }
    }
    updateCatch(r, dt) {
      r.time = Math.max(0, r.time - dt);
      r.elapsed += dt;
      r.next -= dt;
      const paddle = 132 + this.input.x * 80;
      if (r.next <= 0) {
        r.seed++;
        r.stars.push({ x: 42 + ((r.seed * 67) % 177), y: 44, speed: 27 + r.seed % 5 * 3 });
        r.next = .8;
      }
      for (let i = r.stars.length - 1; i >= 0; i--) {
        const s = r.stars[i];
        s.y += s.speed * dt;
        if (s.y >= 102) {
          if (Math.abs(s.x - paddle) < 21) {
            r.score++;
            r.combo++;
            r.best = Math.max(r.best, r.combo);
            r.flash = .3;
            if (r.combo === 1 || r.combo % 3 === 0) this.onEvent('接住星星 · ' + r.score + ' 颗 / ' + r.combo + ' 连击');
          } else r.combo = 0;
          r.stars.splice(i, 1);
        }
      }
      if (r.time === 0) {
        r.active = false;
        this.onEvent('接星结束 · 共 ' + r.score + ' 颗，最高 ' + r.best + ' 连击');
      }
    }
    updateMaze(r, dt) {
      const b = r.ball;
      for (let n = 0; n < 3; n++) {
        const step = dt / 3;
        b.vx = clamp((b.vx + this.input.x * 165 * step) * Math.pow(.3, step), -73, 73);
        b.vy = clamp((b.vy + this.input.y * 165 * step) * Math.pow(.3, step), -73, 73);
        b.x = clamp(b.x + b.vx * step, 22, 218);
        b.y = clamp(b.y + b.vy * step, 47, 108);
        for (const wall of this.walls(r.level)) {
          const near = { x: clamp(b.x, wall.x, wall.x + wall.w), y: clamp(b.y, wall.y, wall.y + wall.h) };
          const dx = b.x - near.x, dy = b.y - near.y, d = Math.hypot(dx, dy);
          if (d < 4.5) {
            if (d > .001) {
              b.x += dx / d * (4.5 - d);
              b.y += dy / d * (4.5 - d);
              const inward = b.vx * dx / d + b.vy * dy / d;
              if (inward < 0) { b.vx -= inward * dx / d; b.vy -= inward * dy / d; }
            } else {
              const left = Math.abs(b.x - wall.x), right = Math.abs(b.x - wall.x - wall.w);
              const top = Math.abs(b.y - wall.y), bottom = Math.abs(b.y - wall.y - wall.h);
              const min = Math.min(left, right, top, bottom);
              if (min === left) { b.x = wall.x - 4.5; b.vx = 0; }
              else if (min === right) { b.x = wall.x + wall.w + 4.5; b.vx = 0; }
              else if (min === top) { b.y = wall.y - 4.5; b.vy = 0; }
              else { b.y = wall.y + wall.h + 4.5; b.vy = 0; }
            }
          }
        }
      }
      if (distance(b, { x: 209, y: 55 }) < 9) {
        r.done = true;
        r.active = false;
        r.score++;
        this.onEvent('星核归位 · 第 ' + (r.level + 1) + ' 关完成，按 A 进入下一关');
      }
    }
    updateLaunch(r, dt) {
      const b = r.ball;
      if (!b) return;
      b.vy += 84 * dt;
      b.x += b.vx * dt;
      b.y += b.vy * dt;
      r.trail.push({ x: b.x, y: b.y });
      if (r.trail.length > 20) r.trail.shift();
      for (const ring of r.rings) {
        if (!ring.hit && distance(b, ring) < 11) {
          ring.hit = true;
          r.score++;
          r.flash = .4;
          this.onEvent('点亮星环 · ' + r.score + ' / 3');
        }
      }
      if (b.x > 239 || b.y > 118 || b.y < 23) {
        r.ball = null;
        r.trail = [];
        if (r.shots === 0 || r.score === 3) {
          r.done = true;
          r.active = false;
          this.onEvent(r.score === 3 ? '三个星环全部点亮 · 按 A 挑战下一关' : '本轮点亮 ' + r.score + ' 个星环 · 按 A 再试一次');
        }
      }
    }
    draw(ctx, time) {
      const r = this.rounds[this.index];
      ctx.save();
      ctx.beginPath(); ctx.rect(0, 22, 240, 97); ctx.clip();
      ctx.fillStyle = C.bg; ctx.fillRect(0, 22, 240, 97);
      text(ctx, labels[this.index], 10, 33, C.amber, 9);
      if (!r.started) {
        pet(ctx, 28, 56, .8, time, false);
        text(ctx, ['TILT TO SCAN', '20 SECOND ROUND', 'ROLL TO THE CORE', '3 SHOTS / 3 RINGS'][this.index], 94, 68, C.green, 8);
        text(ctx, 'PRESS A TO START', 94, 88, C.amber, 8);
        text(ctx, 'B : NEXT GAME', 94, 102, C.dim, 7);
      } else if (this.index === 0) this.drawExplore(ctx, r, time);
      else if (this.index === 1) this.drawCatch(ctx, r, time);
      else if (this.index === 2) this.drawMaze(ctx, r, time);
      else this.drawLaunch(ctx, r, time);
      ctx.restore();
    }
    drawExplore(ctx, r, time) {
      const targets = [{ x: 190, y: 62 }, { x: 126, y: 95 }, { x: 201, y: 100 }, { x: 131, y: 58 }];
      const target = targets[r.target];
      pet(ctx, 17, 56, .9, time, r.flash > 0);
      text(ctx, String(r.score).padStart(2, '0') + ' FOUND', 232, 33, C.green, 8, 'right');
      ctx.strokeStyle = '#30291F'; ctx.lineWidth = .5;
      for (let x = 101; x < 230; x += 16) { ctx.beginPath(); ctx.moveTo(x, 42); ctx.lineTo(x, 112); ctx.stroke(); }
      for (let y = 45; y < 114; y += 16) { ctx.beginPath(); ctx.moveTo(99, y); ctx.lineTo(230, y); ctx.stroke(); }
      star(ctx, target.x, target.y, C.amber, .8);
      const x = Math.round(r.cursor.x), y = Math.round(r.cursor.y);
      ctx.strokeStyle = r.dwell > 0 ? C.green : C.amber; ctx.lineWidth = 1;
      ctx.strokeRect(x - 10, y - 10, 20, 20);
      ctx.beginPath(); ctx.moveTo(x - 15, y); ctx.lineTo(x - 6, y); ctx.moveTo(x + 6, y); ctx.lineTo(x + 15, y); ctx.moveTo(x, y - 15); ctx.lineTo(x, y - 6); ctx.moveTo(x, y + 6); ctx.lineTo(x, y + 15); ctx.stroke();
      if (r.dwell > 0) { ctx.fillStyle = C.green; ctx.fillRect(x - 10, y + 13, 20 * clamp(r.dwell / .85, 0, 1), 2); }
      if (r.flash > 0) text(ctx, 'DISCOVERED!', 13, 111, C.green, 7);
    }
    drawCatch(ctx, r, time) {
      text(ctx, Math.ceil(r.time) + 's', 232, 33, r.time < 6 ? C.pet : C.green, 9, 'right');
      if (r.time === 0) {
        pet(ctx, 21, 58, .8, time, true);
        text(ctx, r.score + ' STARS', 100, 66, C.green, 15);
        text(ctx, 'BEST COMBO ' + r.best, 100, 83, C.amber, 8);
        text(ctx, 'A : PLAY AGAIN', 100, 103, C.dim, 8);
        return;
      }
      pet(ctx, 9, 76, .42, time, r.flash > 0);
      r.stars.forEach(s => star(ctx, s.x, s.y, C.amber, .7));
      ctx.fillStyle = r.flash > 0 ? C.green : C.pet;
      const x = 132 + this.input.x * 80;
      ctx.fillRect(Math.round(x - 20), 105, 40, 4);
      ctx.fillRect(Math.round(x - 22), 102, 4, 5);
      ctx.fillRect(Math.round(x + 18), 102, 4, 5);
      text(ctx, r.score + ' STARS', 12, 45, C.green, 7);
      if (r.combo > 1) text(ctx, 'x' + r.combo, x, 99, C.green, 7, 'center');
    }
    drawMaze(ctx, r, time) {
      text(ctx, 'LV.' + (r.level + 1), 230, 33, C.green, 8, 'right');
      if (r.done) {
        star(ctx, 60, 78, C.green, 3);
        text(ctx, 'CORE RESTORED', 93, 71, C.green, 10);
        text(ctx, 'A : NEXT LEVEL', 93, 91, C.amber, 8);
        return;
      }
      ctx.strokeStyle = C.faint; ctx.lineWidth = 1; ctx.strokeRect(17.5, 42.5, 205, 70);
      ctx.fillStyle = C.faint; this.walls(r.level).forEach(w => ctx.fillRect(w.x, w.y, w.w, w.h));
      ctx.strokeStyle = C.green; ctx.beginPath(); ctx.arc(209, 55, 8, 0, Math.PI * 2); ctx.stroke();
      star(ctx, 209, 55, C.green, .6);
      ctx.fillStyle = C.amber; ctx.beginPath(); ctx.arc(r.ball.x, r.ball.y, 4, 0, Math.PI * 2); ctx.fill();
      ctx.fillStyle = '#FFE1A2'; ctx.fillRect(Math.round(r.ball.x - 1), Math.round(r.ball.y - 2), 2, 2);
    }
    drawLaunch(ctx, r, time) {
      text(ctx, r.shots + ' SHOTS / ' + r.score + ' RINGS', 230, 33, C.green, 7, 'right');
      if (r.done) {
        pet(ctx, 21, 57, .85, time, r.score === 3);
        text(ctx, r.score === 3 ? 'ALL RINGS LIT!' : r.score + ' / 3 RINGS LIT', 96, 69, C.green, 9);
        text(ctx, r.score === 3 ? 'A : NEXT LEVEL' : 'A : TRY AGAIN', 96, 91, C.amber, 8);
        return;
      }
      r.rings.forEach(ring => {
        ctx.strokeStyle = ring.hit ? C.green : C.faint; ctx.lineWidth = ring.hit ? 2 : 1;
        ctx.beginPath(); ctx.arc(ring.x, ring.y, 9, 0, Math.PI * 2); ctx.stroke();
        if (ring.hit) star(ctx, ring.x, ring.y, C.green, .6);
      });
      pet(ctx, 7, 88, .35, time, false);
      const aim = this.launchAim();
      if (!r.ball) {
        ctx.strokeStyle = C.amber; ctx.lineWidth = 1;
        ctx.beginPath(); ctx.moveTo(22, 105); ctx.lineTo(22 + Math.cos(aim.angle) * 23, 105 + Math.sin(aim.angle) * 23); ctx.stroke();
        // Short dotted preview makes angle and power understandable without solving the shot.
        ctx.fillStyle = C.faint;
        for (let t = .15; t < .9; t += .15) {
          const x = 22 + Math.cos(aim.angle) * aim.power * t;
          const y = 105 + Math.sin(aim.angle) * aim.power * t + 42 * t * t;
          if (y > 39 && y < 114) ctx.fillRect(x, y, 1.5, 1.5);
        }
        text(ctx, 'A:FIRE', 231, 112, C.dim, 7, 'right');
      }
      r.trail.forEach((p, i) => { ctx.fillStyle = i % 2 ? C.faint : C.dim; ctx.fillRect(p.x, p.y, 1, 1); });
      if (r.ball) { ctx.fillStyle = C.amber; ctx.beginPath(); ctx.arc(r.ball.x, r.ball.y, 2.5, 0, Math.PI * 2); ctx.fill(); }
      ctx.fillStyle = C.faint; ctx.fillRect(53, 110, 50, 2);
      ctx.fillStyle = C.green; ctx.fillRect(53, 110, 50 * (aim.power - 97) / 70, 2);
    }
  }
  window.ThinCubeGames = ThinCubeGames;
})();
