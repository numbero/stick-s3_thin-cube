(function () {
  'use strict';
  const $ = (s) => document.querySelector(s);
  const $$ = (s) => Array.from(document.querySelectorAll(s));
  const icons = {
    pet: '<path d="M5 5h14v11H5zM2 9h3v4H2zm17 0h3v4h-3zM6 16v4m4-4v4m4-4v4m4-4v4M8 9v2m8-2v2"/>',
    mic: '<rect x="9" y="2" width="6" height="12" rx="3"/><path d="M5 10v2a7 7 0 0014 0v-2M12 19v3m-4 0h8"/>',
    game: '<path d="M7 7h10c3 0 6 11 3 12-2 1-4-3-5-3H9c-1 0-3 4-5 3C1 18 4 7 7 7zM7 10v5m-2-2h4m7-2h.1m2 3h.1"/>',
    link: '<path d="M10 14l4-4m-6 6l-2 2a4 4 0 01-6-6l5-5a4 4 0 016 0m2 10a4 4 0 006 0l5-5a4 4 0 00-6-6l-2 2" transform="translate(1 0) scale(.9)"/>',
    upright: '<rect x="7" y="2" width="10" height="20" rx="2"/><path d="M10 5h4m-3 13h2"/>',
    inverted: '<rect x="7" y="2" width="10" height="20" rx="2"/><path d="M10 19h4m-3-13h2M3 9V5l-2 2m20 8v4l2-2"/>',
    landscape: '<rect x="2" y="7" width="20" height="10" rx="2"/><path d="M18 10v4M6 11v2"/>',
    down: '<path d="M5 9l7-5 7 5v7l-7 5-7-5zM5 9l7 5 7-5m-7 5v7"/>',
    cursor: '<path d="M5 3l14 9-7 2-3 7zM14 15l4 5"/>',
    device: '<rect x="7" y="2" width="10" height="20" rx="2"/><path d="M10 5h4m-3 13h2"/>',
    wave: '<path d="M3 10v4m4-8v12m5-16v20m5-16v12m4-8v4"/>',
    keyboard: '<rect x="2" y="6" width="20" height="13" rx="2"/><path d="M6 10h.1m4 0h.1m4 0h.1m4 0h.1M6 14h.1m4 0h.1m4 0h.1m4 0h.1M8 17h8"/>',
    spark: '<path d="M12 3l2.5 6.5L21 12l-6.5 2.5L12 21l-2.5-6.5L3 12l6.5-2.5z"/>',
    moon: '<path d="M20 14a9 9 0 01-10-11 9 9 0 1010 11z"/>',
    reset: '<path d="M3 10a9 9 0 111 8M3 4v6h6"/>',
    expand: '<path d="M8 3H3v5m13-5h5v5M3 16v5h5m8 0h5v-5"/>',
    desktop: '<rect x="2" y="3" width="20" height="14" rx="2"/><path d="M8 21h8m-4-4v4"/>'
  };
  function hydrateIcons(root = document) {
    root.querySelectorAll('[data-icon]').forEach(el => {
      el.innerHTML = '<svg viewBox="0 0 24 24" aria-hidden="true">' + (icons[el.dataset.icon] || icons.spark) + '</svg>';
    });
  }
  hydrateIcons();
  const screen = $('#screen'), ctx = screen.getContext('2d');
  const C = { bg:'#0d0d0d', amber:'#f8b000', hi:'#ffc94d', green:'#3ddc97', dim:'#735b2a', body:'#d97757', eye:'#140e0a' };
  const defaults = () => ({ scene:'companion', pose:'upright', pane:'device', connected:true, transport:'ble', mic:true, send:true, ambient:true, speaker:true, brightness:80, gain:65, live:false, manual:false, voiceBlocked:false, holdA:false, holdB:false, mood:'idle', moodUntil:0, pair:false, asleep:false, restAt:0, thought:false, thoughtDwell:0, thoughtCaught:false, thoughtAt:0, tiltX:0, tiltY:0, aBinding:'⌥ Space', bBinding:'⌘ ⇧ M', tapBinding:'⌘ Return', tour:-1, presentation:false });
  let s = defaults(), lastTime=0, elapsed=0, lastUi=0, toastTimer, pairTimer, lastDraw=0;
  const reducedMotion = window.matchMedia('(prefers-reduced-motion: reduce)').matches;
  const game = new window.ThinCubeGames(message => event(message));
  const scenes = {
    companion:{title:'像伙伴一样回应，而非等待指令。', body:'一颗方眼、一次轻跳，用克制的动作让日常有一点温度。', hint:'点击机身 A 键；再移动指针，把念头轻轻收好', callout:'轻触，打个招呼', pane:'device', pose:'upright'},
    voice:{title:'翻转表达意图，按住完成动作。', body:'LIVE 是传音状态，灯色是快捷键状态。松开 A，声音仍然继续。', hint:'倒置进入语音；按住 A，让对讲机悬浮到身侧', callout:'按住，保持快捷键', pane:'voice', pose:'inverted'},
    games:{title:'倾斜一点，发现一个小宇宙。', body:'两颗按键和一个姿态传感器，构成四种轻量玩法的共同语言。', hint:'A 开始 · B 切换 · 移动指针或方向键模拟倾斜', callout:'开始 / 发射', pane:'device', pose:'landscape'},
    pairing:{title:'连接的第一步，是建立信任。', body:'设备显示配对码，Mac 完成授权。把抽象的连接变成看得见的确认。', hint:'点击右侧「连接设备」，输入左侧屏幕六位码', callout:'设备端确认', pane:'device', pose:'upright'}
  };
  const tours = [
    ['companion','先认识它，再使用它。','按 A 打个招呼。移动指针把光点带回中央，稳住一会儿。'],
    ['voice','把它翻过来，变成语音入口。','按住 A 观察绿灯，松开后 LIVE 仍亮着。也可试试双敲机身。'],
    ['games','横过来，留一点探索时间。','按 A 开始，移动指针控制。按 B 试试接星、迷宫与弹射。'],
    ['pairing','最后，体验第一次连接。','点击 Mac 上的连接设备，输入左侧配对码 012345。']
  ];
  function event(message) {
    $('#latest-event').textContent=message;
    $('.event-pulse').animate([{opacity:.2,transform:'scale(1)'},{opacity:1,transform:'scale(1.8)'},{opacity:1,transform:'scale(1)'}],{duration:450});
  }
  function toast(message) {
    clearTimeout(toastTimer); $('#toast').textContent=message; $('#toast').hidden=false;
    toastTimer=setTimeout(()=>$('#toast').hidden=true,3000);
  }
  function releaseKeys() { s.holdA=false;s.holdB=false;$('#button-a').classList.remove('held');$('#button-b').classList.remove('held');$('#a-token')?.classList.remove('active');$('#b-token')?.classList.remove('active'); }
  function voiceAllowed(){return s.connected&&s.mic&&s.send&&!s.asleep&&!s.pair;}
  function reconcileVoice(){
    const next=voiceAllowed()&&!s.voiceBlocked&&(s.manual||s.pose==='inverted');
    if(s.live&&!next){releaseKeys();s.manual=false;}
    s.live=next;
  }
  function setScene(name) {
    const scene=scenes[name]; if(!scene)return;
    if($('#pair-dialog').open)$('#pair-dialog').close();
    s.scene=name;s.pane=scene.pane;s.pair=name==='pairing';s.thought=false;s.thoughtCaught=false;s.manual=false;
    if(name==='pairing'){s.connected=false;event('发现附近的 ThinCube · 等待 PIN 配对');}
    setPose(scene.pose, false); render();
    if(name!=='pairing') event(name==='voice' ? s.live?'倒置已确认 · 开始模拟传音':'设备已倒置 · 请先连接并启用麦克风':name==='games'?'横屏就绪 · 按 A 开始'+game.state.name:'Clawd 已准备好，等你打个招呼。');
  }
  function setPose(pose, announce=true) {
    if(announce&&!s.pair&&pose!=='down')s.scene={upright:'companion',inverted:'voice',landscape:'games'}[pose];
    releaseKeys();s.pose=pose;s.asleep=false;s.restAt=0;s.thought=false;s.voiceBlocked=false;
    if(pose!=='landscape')game.pause();
    if(pose==='down'){s.restAt=elapsed+1.5;s.manual=false;}
    if(pose==='landscape')s.pane='device';
    if(pose==='inverted')s.pane='voice';
    if(pose==='upright')s.pane='device';
    if(pose!=='inverted'&&!s.manual)s.live=false;
    reconcileVoice();
    if(announce)event({upright:'恢复正立 · Clawd 回到陪伴状态',inverted:s.live?'倒置已确认 · 开始模拟传音':'倒置就绪 · 需要连接并启用麦克风',landscape:'横持设备 · B 切换玩法，A 开始',down:'屏幕朝下 · 稍候进入安静休息'}[pose]);
    render();
  }
  function render() {
    $$('.scenario-tab').forEach(el=>{const a=el.dataset.scene===s.scene;el.classList.toggle('active',a);el.setAttribute('aria-selected',a);});
    $$('.pose-button').forEach(el=>{const a=el.dataset.pose===s.pose;el.classList.toggle('active',a);el.setAttribute('aria-pressed',a);});
    $$('.mac-nav').forEach(el=>{const a=el.dataset.pane===s.pane;el.classList.toggle('active',a);el.setAttribute('aria-pressed',a);});
    const scene=scenes[s.scene];$('#note-title').textContent=scene.title;$('#note-body').textContent=scene.body;$('#note-index').textContent=String(Object.keys(scenes).indexOf(s.scene)+1).padStart(2,'0');
    const small=window.innerWidth<=900 ? .92:1;
    const scale=window.innerWidth<=650?.94:small;
    $('#device-rotator').style.transform='rotate('+({upright:-8,inverted:180,landscape:90,down:-8}[s.pose])+'deg) scale('+scale+')';
    screen.width=s.pose==='landscape'?240:135;screen.height=s.pose==='landscape'?135:240;
    screen.style.transform=s.pose==='landscape'?'rotate(-90deg)':s.pose==='inverted'?'rotate(180deg)':'none';
    screen.style.width=s.pose==='landscape'?'213px':'100%';screen.style.height=s.pose==='landscape'?'118px':'100%';
    screen.style.position='absolute';screen.style.left=s.pose==='landscape'?'-47.5px':'0';screen.style.top=s.pose==='landscape'?'47.5px':'0';
    screen.style.opacity=s.asleep?'0':'1';screen.style.filter='brightness('+(.25+s.brightness/100*.75)+')';
    $('#device-back').style.display=s.pose==='down'?'flex':'none';
    $('#sleep-caption').hidden=s.pose!=='down';
    $('#device-callout').hidden=s.pose==='landscape'||s.pose==='down';
    $('#device-callout').innerHTML='<span class="callout-line"></span><span><strong>A</strong> '+(s.pose==='inverted'?'按住，保持快捷键':scene.callout)+'</span>';
    const landscape=s.pose==='landscape';$('#tilt-controls').hidden=!landscape;
    $('#hardware-hint span:last-child').textContent=s.pose==='down'?'点击正立，拿起后恢复陪伴':landscape?'A 开始 · B 切换 · 指针 / 方向键控制倾斜':s.pose==='inverted'?'按住 A/B 保持快捷键 · 松开后继续传音':scene.hint;
    $('.coord-top').textContent=landscape?'240 × 135 PX':'135 × 240 PX';
    $('#link-badge').innerHTML='<span style="background:'+(s.connected?'var(--status)':'var(--status-offline)')+'"></span>'+(s.connected?'双端状态同步':'等待设备授权');
    $('#sidebar-state').textContent=s.connected?'已连接':'未连接';$('#sidebar-dot').style.background=s.connected?'var(--status)':'var(--status-offline)';
    $('#mac-status-text').innerHTML='<span class="status-dot" style="background:'+(s.connected?'var(--status)':'var(--status-offline)')+'"></span>'+(s.connected?(s.live?'传音中':'在线')+' · ThinCube':'等待连接 · ThinCube');
    $('#transport-text').textContent=s.transport==='ble'?'Bluetooth LE':'Wi-Fi · 2.4 GHz';
    renderPane();
  }
  function toggleRow(label,key,disabled=false) {return '<div class="setting-row"><span>'+label+'</span><button class="switch" role="switch" aria-label="'+label+'" aria-checked="'+s[key]+'" data-toggle="'+key+'" '+(disabled?'disabled':'')+'></button></div>';}
  function renderPane(){
    $$('.mac-nav').forEach(el=>{const a=el.dataset.pane===s.pane;el.classList.toggle('active',a);el.setAttribute('aria-pressed',a);});
    const detail=$('#mac-detail');let html='';
    if(s.pane==='device'){
      html='<h2 class="pane-heading">我的设备<span class="'+(s.connected?'status-positive':'')+'">'+(s.connected?'CONNECTED':'DISCOVERED')+'</span></h2><p class="pane-description">让每个动作，都有自然的回应。</p>';
      if(!s.connected)html+='<div class="pair-card"><span data-icon="link"></span><p>附近发现一台 ThinCube<br>等待你建立信任连接</p><button class="small-button" data-action="pair">连接设备 →</button></div>';
      else html+='<div class="device-summary"><span class="summary-device"></span><div class="summary-info"><strong>ThinCube</strong><small>Clawd · '+(s.pose==='landscape'?game.state.name:s.asleep?'安静休息':s.live?'语音传输中':'日常陪伴')+'</small></div><span class="battery-value">86<small>%</small></span></div><div class="setting-row"><span>连接方式</span><div class="segmented-small"><button data-transport="ble" class="'+(s.transport==='ble'?'active':'')+'">蓝牙</button><button data-transport="wifi" class="'+(s.transport==='wifi'?'active':'')+'">Wi-Fi</button></div></div><div class="setting-row"><label for="brightness">屏幕亮度</label><span class="inline-range"><input id="brightness" type="range" min="10" max="100" value="'+s.brightness+'" aria-label="屏幕亮度"><span id="brightness-value">'+s.brightness+'%</span></span></div><div class="setting-row"><span>姿态校准</span><span class="setting-value">已校准 ✓</span></div><div class="setting-row"><span>自动休眠</span><span class="setting-value">5 / 10 / 20 分钟</span></div><div class="setting-row"><span>连接管理</span><button class="small-button" data-action="disconnect">断开连接</button></div>';
    }
    if(s.pane==='voice'){
      html='<h2 class="pane-heading">声音<span id="voice-state" class="'+(s.live?'status-positive':'')+'">'+(s.live?'LIVE · 模拟':'STANDBY')+'</span></h2><p class="pane-description">翻转设备，把想法送到屏幕另一端。</p><div class="waveform-box '+(s.live?'active':'')+'"><span class="waveform-label">'+(s.live?'SIMULATED LEVEL':'NO AUDIO CAPTURE')+'</span>'+Array.from({length:32},()=>'<i></i>').join('')+'</div>'+toggleRow('启用麦克风','mic',!s.connected)+toggleRow('允许向 Mac 传音','send',!s.connected||!s.mic)+toggleRow('环境声音互动','ambient',!s.connected||!s.mic)+toggleRow('扬声器音效','speaker',!s.connected)+'<div class="setting-row"><label for="gain">输入增益</label><span class="inline-range"><input id="gain" type="range" min="0" max="100" value="'+s.gain+'" aria-label="输入增益" '+(!s.mic||!s.connected?'disabled':'')+'><span id="gain-value">'+s.gain+'%</span></span></div><div class="setting-row"><span>BlackHole 2ch</span><span class="setting-value">演示通路已就绪</span><button class="small-button" data-action="manual" '+(!voiceAllowed()?'disabled':'')+'>'+(s.live?'停止传音':'开始传音')+'</button></div>';
    }
    if(s.pane==='keys'){
      const options=['⌥ Space','⌘ ⇧ M','⌘ Return','未绑定'];
      const select=(key,label)=>'<select class="key-select" data-binding="'+key+'" aria-label="'+label+'">'+options.map(v=>'<option '+(s[key]===v?'selected':'')+'>'+v+'</option>').join('')+'</select>';
      html='<h2 class="pane-heading">实体快捷键<span>SIMULATED</span></h2><p class="pane-description">按住保持，松开释放。独立双敲，一触即发。</p><div class="setting-row"><span><kbd>A</kbd> 对讲时按住</span>'+select('aBinding','A 键快捷键')+'</div><div class="setting-row"><span><kbd>B</kbd> 对讲时按住</span>'+select('bBinding','B 键快捷键')+'</div><div class="setting-row"><span>双敲机身</span>'+select('tapBinding','双敲快捷键')+'</div><div class="shortcut-demo"><div class="shortcut-token '+(s.holdA?'active':'')+'" id="a-token">A<small>按住保持</small></div><div class="shortcut-token '+(s.holdB?'active':'')+'" id="b-token">B<small>按住保持</small></div><button class="shortcut-token" data-action="tap" id="tap-token">TAP × 2<small>点击模拟</small></button></div><p class="voice-caption">浏览器内反馈，不发送系统按键</p><div class="setting-row"><span>快捷键通路</span><span class="setting-value">演示已就绪 ✓</span></div>';
    }
    detail.innerHTML=html;hydrateIcons(detail);
  }
  function press(which){
    if(which==='a'&&s.holdA||which==='b'&&s.holdB)return;
    if(s.pose==='down'){setPose('upright');return;}
    if(s.pair){event('请在 Mac 中输入屏幕配对码 012345');return;}
    if(which==='a'){
      s.holdA=true;$('#button-a').classList.add('held');
      if(s.pose==='landscape'){game.action();event('A · '+game.state.name+' / '+(game.state.status==='playing'?'进行中':'就绪'));}
      else if(s.live){event(s.aBinding==='未绑定'?'A 尚未绑定快捷键':'模拟按下 '+s.aBinding+' · 语音持续传输');s.pane='keys';renderPane();}
      else{s.mood='excited';s.moodUntil=elapsed+2;s.thought=true;s.thoughtCaught=false;s.thoughtDwell=0;s.thoughtAt=elapsed;event('Clawd 轻轻一跳 · 一个念头出现了，移动指针把它收好');beep();}
    }else{
      s.holdB=true;$('#button-b').classList.add('held');
      if(s.pose==='landscape'){game.select(game.state.index+1);s.tiltX=0;s.tiltY=0;$('#tilt-x').value=0;$('#tilt-y').value=0;event('B · 切换到'+game.state.name+'，按 A 开始 / 继续');renderPane();}
      else if(s.live){event(s.bBinding==='未绑定'?'B 尚未绑定快捷键':'模拟按下 '+s.bBinding+' · 语音持续传输');s.pane='keys';renderPane();}
      else{s.mic=!s.mic;reconcileVoice();event(s.mic?'设备麦克风已开启 · 模拟':'设备麦克风已关闭');render();}
    }
  }
  function release(which){
    const was=which==='a'?s.holdA:s.holdB;
    if(which==='a'){s.holdA=false;$('#button-a').classList.remove('held');}else{s.holdB=false;$('#button-b').classList.remove('held');}
    if(s.live&&was&&s.pose!=='landscape'){event('已释放 '+(which==='a'?s.aBinding:s.bBinding)+' · LIVE 仍持续传音');if(s.pane==='keys')renderPane();}
  }
  function tap(){
    if(!s.live){toast('双敲快捷键在倒置传音时使用。');return;}
    s.pane='keys';renderPane();$('#tap-token')?.classList.add('active');setTimeout(()=>$('#tap-token')?.classList.remove('active'),650);
    event(s.tapBinding==='未绑定'?'双敲尚未绑定':'双敲 · 模拟一次 '+s.tapBinding+' 的按下与释放');
  }
  function beep(){
    if(!s.speaker||s.live)return;
    // This locally generated confirmation tone is optional; no microphone is requested.
    try{const Audio=window.AudioContext||window.webkitAudioContext;if(!Audio)return;const a=new Audio();const o=a.createOscillator(),g=a.createGain();o.type='sine';o.frequency.setValueAtTime(680,a.currentTime);o.frequency.exponentialRampToValueAtTime(960,a.currentTime+.1);g.gain.setValueAtTime(0,a.currentTime);g.gain.linearRampToValueAtTime(.018,a.currentTime+.01);g.gain.exponentialRampToValueAtTime(.001,a.currentTime+.15);o.connect(g);g.connect(a.destination);o.start();o.stop(a.currentTime+.16);o.onended=()=>a.close();}catch{}
  }
  function openPair(){s.pair=true;s.pose='upright';s.live=false;s.manual=false;render();$('#pair-pin').value='';$('#pin-error').textContent='';$('#pair-dialog').showModal();}
  function setPage(name){
    $('#demo-page').hidden=name!=='demo';$('#story-page').hidden=name!=='story';
    $$('.nav-link').forEach(el=>{el.classList.toggle('active',el.dataset.page===name);if(el.dataset.page===name)el.setAttribute('aria-current','page');else el.removeAttribute('aria-current');});
    if(name==='story'){endTour();game.pause();releaseKeys();if(s.presentation)togglePresentation();}
    location.hash=name;window.scrollTo({top:0,behavior:reducedMotion?'instant':'smooth'});
  }
  function showTour(index){s.tour=index;const t=tours[index];setScene(t[0]);$('#tour-counter').textContent=String(index+1).padStart(2,'0')+' / 04';$('#tour-title').textContent=t[1];$('#tour-description').textContent=t[2];$('#tour-next').innerHTML=index===3?'完成体验 <span>✓</span>':'下一个片段 <span>→</span>';$('#tour-progress').style.width=(index+1)*25+'%';$('#tour-bar').hidden=false;$('.lab').scrollIntoView({behavior:reducedMotion?'instant':'smooth',block:'start'});}
  function endTour(){s.tour=-1;$('#tour-bar').hidden=true;}
  function togglePresentation(){s.presentation=!s.presentation;document.body.classList.toggle('is-presentation',s.presentation);$('#presentation-button').innerHTML='<span data-icon="expand"></span>'+(s.presentation?'退出演示':'演示模式');hydrateIcons($('#presentation-button'));window.scrollTo({top:0});render();}
  function text(value,x,y,color=C.amber,size=8,align='left'){ctx.fillStyle=color;ctx.font=size+'px ui-monospace, SFMono-Regular, Menlo, monospace';ctx.textAlign=align;ctx.textBaseline='alphabetic';ctx.fillText(value,x,y);}
  function rect(x,y,w,h,c){ctx.fillStyle=c;ctx.fillRect(Math.round(x),Math.round(y),Math.ceil(w),Math.ceil(h));}
  function line(x,y,w,c){rect(x,y,w,1,c);}
  function star(x,y,scale=1,color=C.hi){rect(x-3*scale,y,7*scale,scale,color);rect(x,y-3*scale,scale,7*scale,color);rect(x-scale,y-scale,3*scale,3*scale,color);}
  function pet(x,y,k,t){
    const excited=s.mood==='excited'&&elapsed<s.moodUntil;
    let bounce=excited?Math.abs(Math.sin((s.moodUntil-elapsed)*4))*-4:reducedMotion?0:Math.sin(t*1.7)*.6;
    if(s.live)bounce=-Math.sin(t*4)*.5-(s.holdA?1:0);
    ctx.save();ctx.translate(Math.round(x),Math.round(y+bounce));ctx.scale(k,k);
    const skin=s.asleep?'#8a4a34':C.body;
    [6,18,42,54].forEach(a=>rect(a,39,6,13,skin));rect(0,13-(s.live?2:0),6,13,skin);rect(60,13-(s.live?2:0),6,13,skin);rect(6,0,54,39,skin);
    const blink=!reducedMotion&&t%4.6>4.43;const h=s.asleep||blink?1.5:6.5;const eyeShift=s.live?1:Math.sin(t*.7)>0?1:0;
    rect(12+eyeShift,19.5-h,6,h,C.eye);rect(48+eyeShift,19.5-h,6,h,C.eye);
    if(excited&&!s.live){star(-4,8,.5);star(71,23,.5);}
    if(s.live){const rx=75,ry=s.holdA?3:24+Math.sin(t*2);rect(rx+10,ry-13,3,14,'#b5a58c');rect(rx,ry,17,29,'#87755a');rect(rx+2,ry+3,13,23,'#302a23');rect(rx+4,ry+6,9,5,'#a68543');for(let n=0;n<3;n++)rect(rx+4,ry+14+n*3,8,1.5,'#a18a66');rect(rx+14,ry+12,3,8,s.holdA?C.green:'#ff4d4f');star(rx-4,ry+12,.25);star(rx-7,ry+24,.25);}
    ctx.restore();
  }
  function statusHeader(width,landscape){
    text(s.live?'LIVE':s.connected?'BLE':'---',5,11,s.live?C.green:C.amber,7);
    if(s.transport==='wifi'&&s.connected&&!s.live){rect(4,3,22,10,C.bg);text('WiFi',4,11,C.amber,7);}
    const bx=width-29;ctx.strokeStyle=C.amber;ctx.lineWidth=1;ctx.strokeRect(bx,4,18,8);rect(bx+18,6,2,4,C.amber);rect(bx+2,6,12,4,C.amber);line(4,18,width-8,C.dim);
    if(landscape)text(game.state.name==='目标探索'?'EXPLORE':game.state.index===1?'CATCH':game.state.index===2?'MAZE':'LAUNCH',width/2,11,C.amber,7,'center');
  }
  function draw(t,dt){
    const w=screen.width,h=screen.height;rect(0,0,w,h,C.bg);if(s.asleep)return;
    if(s.pose==='landscape'&&!s.pair){statusHeader(w,true);game.move(s.tiltX,s.tiltY);if(!$('#demo-page').hidden&&!document.hidden&&!$$('dialog[open]').length)game.update(dt);game.draw(ctx,t);line(4,119,w-8,C.dim);text('A:PLAY',5,131,C.amber,7);text('B:NEXT',w-5,131,C.amber,7,'right');return;}
    statusHeader(135,false);
    if(s.pair){text('HELLO,',8,46,C.amber,16);text('THINCUBE.',8,65,C.amber,16);text(s.connected?'PAIRED':'PAIR PIN',8,94,C.dim,8);text('012345',7,122,C.hi,27);text('Connect on your Mac',8,143,C.amber,7);line(8,158,119,C.dim);pet(45,173,.68,t);text(s.transport==='ble'?'BLUETOOTH LE':'WI-FI',8,230,C.green,7);return;}
    text(s.live?'VOICE':'CLAWD',8,43,C.amber,19);text(s.live?'STAY IN THE FLOW.':s.mic?'A LITTLE CURIOUS.':'QUIET COMPANY.',8,57,C.dim,6);
    pet(s.live?10:16,s.live?92:82,s.live?1.15:1.55,t);
    if(s.live){
      const level=.25+(.5+.5*Math.sin(t*9))*.6;
      for(let i=0;i<22;i++){const bh=3+Math.abs(Math.sin(t*7+i*1.7))*17*level;rect(10+i*5.2,174-bh/2,3,bh,C.green);}
      text(s.holdA?'SHORTCUT HELD':s.holdB?'B KEY HELD':'AUDIO IS LIVE',8,195,C.green,8);
      text('Release key, keep talking.',8,208,C.dim,6);
    }else if(s.thought){
      if(!s.thoughtCaught){const targetX=67+s.tiltX*44,targetY=165+s.tiltY*15;ctx.strokeStyle='#554725';ctx.strokeRect(57,155,20,20);star(targetX,targetY,.65);if(Math.hypot(targetX-67,targetY-165)<9&&elapsed-s.thoughtAt>.8)s.thoughtDwell+=dt;else s.thoughtDwell=0;if(s.thoughtDwell>1.2){s.thoughtCaught=true;s.mood='excited';s.moodUntil=elapsed+2;event('You caught it! · 一个小小念头，被稳稳收好');beep();}text('I dropped a thought.',8,190,C.amber,8);text('Catch it gently?',8,203,C.amber,8);}else{text('You caught it!',8,185,C.hi,9);text('Can we keep it?',8,201,C.amber,8);star(111,175,.5);}
    }else{text('A tiny world,',8,186,C.amber,9);text('a little wonder.',8,202,C.amber,9);}
    text(s.connected?'● Mac online':'○ Mac offline',8,221,s.connected?C.green:C.dim,7);line(4,227,127,C.dim);text(s.live?'A:KEY':'A:PLAY',8,238,C.amber,7);text(s.live?'B:KEY':'B:MUTE',128,238,C.amber,7,'right');
  }
  function animate(timestamp){
    const dt=Math.min((timestamp-lastTime)/1000||0,.05);lastTime=timestamp;elapsed+=dt;
    if(s.restAt&&elapsed>=s.restAt){s.restAt=0;s.asleep=true;reconcileVoice();event('屏幕朝下 1.5 秒 · 安静休息，拿起即可唤醒');render();}
    if(pressed.size&&(s.pose==='landscape'||s.thought)){
      const x=(pressed.has('ArrowRight')?1:0)-(pressed.has('ArrowLeft')?1:0);
      const y=(pressed.has('ArrowDown')?1:0)-(pressed.has('ArrowUp')?1:0);
      s.tiltX=Math.max(-1,Math.min(1,s.tiltX+x*dt*.8));s.tiltY=Math.max(-1,Math.min(1,s.tiltY+y*dt*.8));
      $('#tilt-x').value=s.tiltX*100;$('#tilt-y').value=s.tiltY*100;
    }
    // Render at 30 fps while physics uses real elapsed frame time.
    if(timestamp-lastDraw>=32){draw(reducedMotion?0:elapsed,Math.min((timestamp-lastDraw)/1000,.05));lastDraw=timestamp;}
    if(timestamp-lastUi>90){lastUi=timestamp;const waves=$$('.waveform-box i');waves.forEach((el,i)=>el.style.height=(s.live?3+Math.abs(Math.sin(elapsed*8+i*1.5))*24*s.gain/100:3)+'px');}
    requestAnimationFrame(animate);
  }
  document.addEventListener('click',e=>{
    const tab=e.target.closest('[data-scene]');if(tab){setScene(tab.dataset.scene);return;}
    const pose=e.target.closest('[data-pose]');if(pose){setPose(pose.dataset.pose);return;}
    const pane=e.target.closest('[data-pane]');if(pane){s.pane=pane.dataset.pane;render();return;}
    const page=e.target.closest('[data-page]');if(page){setPage(page.dataset.page);return;}
    const close=e.target.closest('[data-close]');if(close){$('#'+close.dataset.close).close();return;}
    const toggle=e.target.closest('[data-toggle]');if(toggle&&!toggle.disabled){s[toggle.dataset.toggle]=!s[toggle.dataset.toggle];if(toggle.dataset.toggle==='mic'&&!s.mic)s.manual=false;reconcileVoice();event(toggle.getAttribute('aria-label')+(s[toggle.dataset.toggle]?'已开启':'已关闭'));render();return;}
    const transport=e.target.closest('[data-transport]');if(transport&&s.transport!==transport.dataset.transport){s.transport=transport.dataset.transport;s.manual=false;s.voiceBlocked=true;releaseKeys();s.live=false;render();event('模拟切换到 '+(s.transport==='ble'?'蓝牙':'Wi-Fi')+' · 旧语音会话已结束');toast('链路已切换。重新正立再倒置，可开始新的姿态语音。');return;}
    const action=e.target.closest('[data-action]');if(action&&!action.disabled){
      if(action.dataset.action==='pair')openPair();
      if(action.dataset.action==='disconnect'){s.connected=false;s.manual=false;reconcileVoice();event('设备已断开 · 音频与快捷键已释放');render();}
      if(action.dataset.action==='tap')tap();
      if(action.dataset.action==='manual'){if(s.live){s.manual=false;s.voiceBlocked=true;}else{s.manual=true;s.voiceBlocked=false;}reconcileVoice();event(s.live?'手动开始模拟传音':'传音已停止 · 再次翻转或点击开始，可开启新会话');render();}
    }
  });
  $('#mac-detail').addEventListener('input',e=>{
    if(e.target.id==='brightness'){s.brightness=Number(e.target.value);$('#brightness-value').textContent=s.brightness+'%';screen.style.filter='brightness('+(.25+s.brightness/100*.75)+')';}
    if(e.target.id==='gain'){s.gain=Number(e.target.value);$('#gain-value').textContent=s.gain+'%';}
  });
  $('#mac-detail').addEventListener('change',e=>{if(e.target.dataset.binding){s[e.target.dataset.binding]=e.target.value;event('快捷键已更新为 '+e.target.value+' · 仅演示反馈');}});
  ['a','b'].forEach(which=>{
    $('#button-'+which).addEventListener('pointerdown',e=>{e.preventDefault();e.currentTarget.setPointerCapture(e.pointerId);press(which);});
    $('#button-'+which).addEventListener('pointerup',()=>release(which));
    $('#button-'+which).addEventListener('pointercancel',()=>release(which));
    $('#button-'+which).addEventListener('lostpointercapture',()=>release(which));
    $('#button-'+which).addEventListener('click',e=>{if(e.detail===0){press(which);release(which);}});
  });
  $('#device').addEventListener('dblclick',e=>{if(!e.target.closest('button'))tap();});
  $('#device-stage').addEventListener('pointermove',e=>{if(e.target.closest('button'))return;const r=e.currentTarget.getBoundingClientRect();s.tiltX=Math.max(-1,Math.min(1,((e.clientX-r.left)/r.width-.5)*2.5));s.tiltY=Math.max(-1,Math.min(1,((e.clientY-r.top)/r.height-.5)*2.5));$('#tilt-x').value=s.tiltX*100;$('#tilt-y').value=s.tiltY*100;});
  ['x','y'].forEach(axis=>$('#tilt-'+axis).addEventListener('input',e=>s[axis==='x'?'tiltX':'tiltY']=Number(e.target.value)/100));
  const pressed=new Set();
  document.addEventListener('keydown',e=>{
    if(e.key==='Escape'){if(s.presentation)togglePresentation();if(s.tour>=0)endTour();releaseKeys();pressed.clear();return;}
    if(e.target.closest('input,select,textarea')||$$('dialog[open]').length||$('#demo-page').hidden)return;
    if(e.target.closest('button')&&(e.key===' '||e.key==='Enter'))return;
    const key=e.key.toLowerCase();if(['a','b'].includes(key)){if(!e.repeat){e.preventDefault();press(key);}return;}
    if(e.key.startsWith('Arrow')&&(s.pose==='landscape'||s.thought)){e.preventDefault();pressed.add(e.key);}
  });
  document.addEventListener('keyup',e=>{const key=e.key.toLowerCase();if(['a','b'].includes(key))release(key);pressed.delete(e.key);});
  window.addEventListener('blur',()=>{releaseKeys();pressed.clear();s.tiltX=s.tiltY=0;});
  document.addEventListener('visibilitychange',()=>{if(document.hidden)releaseKeys();});
  $('#pair-form').addEventListener('submit',e=>{e.preventDefault();if($('#pair-pin').value!=='012345'){$('#pin-error').textContent='配对码不一致，请再看一眼设备屏幕。';$('#pair-pin').setAttribute('aria-invalid','true');return;}$('#pair-pin').removeAttribute('aria-invalid');$('#pin-error').textContent='';const submit=$('#pair-form button[type=submit]');submit.disabled=true;submit.textContent='正在建立连接…';pairTimer=setTimeout(()=>{submit.disabled=false;submit.innerHTML='确认配对 <span>→</span>';$('#pair-dialog').close();s.connected=true;s.pair=false;s.mood='excited';s.moodUntil=elapsed+2;event('PIN 验证完成 · ThinCube 已连接，欢迎认识 Clawd');render();toast('配对成功。连接与麦克风状态已同步。');},650);});
  $('#pair-dialog').addEventListener('close',()=>{clearTimeout(pairTimer);const b=$('#pair-form button[type=submit]');b.disabled=false;b.innerHTML='确认配对 <span>→</span>';});
  $('#help-button').addEventListener('click',()=>{game.pause();releaseKeys();$('#help-dialog').showModal();});
  $('#reset-button').addEventListener('click',()=>{endTour();const presentation=s.presentation;s=defaults();s.presentation=presentation;game.reset();$('#tilt-x').value=0;$('#tilt-y').value=0;render();event('演示已重置 · 所有状态回到初次见面');toast('已重置，Clawd 又准备好了。');});
  $('#tour-button').addEventListener('click',()=>{setPage('demo');showTour(0);});
  $('#tour-next').addEventListener('click',()=>{if(s.tour<3)showTour(s.tour+1);else{endTour();toast('四个片段已完成。继续自由探索，或查看产品与工程。');}});
  $('#tour-close').addEventListener('click',endTour);
  $('#presentation-button').addEventListener('click',togglePresentation);
  $('#case-link').addEventListener('click',()=>setPage('story'));$('#back-demo').addEventListener('click',()=>setPage('demo'));
  $('.brand').addEventListener('click',e=>{e.preventDefault();setPage('demo');});
  let resizeTimer;window.addEventListener('resize',()=>{clearTimeout(resizeTimer);resizeTimer=setTimeout(render,120);});
  window.addEventListener('hashchange',()=>{const name=location.hash==='#story'?'story':'demo';if($('#story-page').hidden===(name==='story'))setPage(name);});
  render();if(location.hash==='#story')setPage('story');requestAnimationFrame(animate);
}());
