{
const $=(q,e=document)=>e.querySelector(q),$$=(q,e=document)=>[...e.querySelectorAll(q)];
const calm=matchMedia('(prefers-reduced-motion:reduce)').matches;
const wait=ms=>new Promise(r=>setTimeout(r,ms));
// videos play only while someone can see them
const seen=new Map(),watch=new IntersectionObserver(es=>{for(const e of es)seen.get(e.target)?.(e.isIntersecting)},{threshold:.35});
const onSee=(el,f)=>{seen.set(el,f);watch.observe(el)};
const go=v=>v.play().catch(()=>{});

// ---- Bury looks at you
{const b=$('.bury'),p=$('.bury-pic');let busy=false,shown=-1;const show=i=>{if(i===shown)return;shown=i;p.style.backgroundPosition=`${(i%7)/6*100}% ${Math.floor(i/7)/3*100}%`};show(10);
 const cut=[-.62,-.34,-.12,.12,.34,.62];let last=10;
 addEventListener('pointermove',e=>{const r=b.getBoundingClientRect();if(r.bottom<0)return;const x=(e.clientX-(r.left+r.width/2))/innerWidth*1.7,y=(e.clientY-(r.top+r.height*.33))/innerHeight;last=cut.filter(c=>x>c).length+7*(y<-.16?0:y<.3?1:2);if(!busy)show(last)},{passive:true});
 b.addEventListener('click',async()=>{busy=true;b.classList.remove('poke');void b.offsetWidth;b.classList.add('poke');show(22);await wait(420);show(21);await wait(700);show(10);await wait(900);busy=false});
 if(!calm)(async()=>{for(;;){await wait(2600+Math.random()*4200);if(busy)continue;show(21);await wait(120);if(!busy)show(last)}})()}

// ---- the film
{const v=$('#reel'),s=$('.screen');$('.play').onclick=()=>{s.classList.add('playing');v.controls=true;go(v);v.focus()}}

// ---- hot reload: the picture is one recording, cut where each number lands
{const s=$('.hot .stage'),v=$('video',s),sign=$('.sign',s),o=$('output',s);const part={1:[.1,2.8,1],10:[2.95,5.75,0],500:[5.95,11.9,0]};let cur=part[1],job=0;
 v.addEventListener('timeupdate',()=>{if(v.currentTime>=cur[1]){if(cur[2]&&!calm)v.currentTime=cur[0];else v.pause()}});
 onSee(s,on=>{if(!on)v.pause();else if(v.currentTime<cur[1]-.05){if(v.currentTime<cur[0])v.currentTime=cur[0];if(!calm)go(v)}});
 $$('input',s).forEach(i=>i.onchange=async()=>{const me=++job,n=i.value;sign.classList.remove('bad');o.textContent='Saved. Building.';const t=performance.now();
  if(n==='lots'){await wait(700);if(me!==job)return;sign.classList.add('bad');o.innerText='rejected unbound_name: lots\nThe old code keeps playing.';return}
  while(performance.now()-t<2050){await wait(90);if(me!==job)return;o.textContent=`Saved. Building. ${((performance.now()-t)/1000).toFixed(1)} s`}
  cur=part[n];v.currentTime=cur[0];go(v);o.textContent=`Running, ${((performance.now()-t)/1000).toFixed(1)} s after the save. ${{1:'One sausage.',10:'Ten sausages.',500:'Five hundred. That is enough sausages.'}[n]}`})}

// ---- the loop
{const s=$('.loop .stage'),v=$('video',s),bar=$('.reelbar i',s),ver=$('.verdict',s);const say={5:'No.',8:'There.',40:'Certainly not.'};let on=false;onSee(s,x=>{on=x;if(x&&!calm)go(v);else v.pause()});
 $$('button',s).forEach(b=>b.onclick=()=>{$$('button',s).forEach(q=>q.setAttribute('aria-pressed',q===b));v.src=`video/jump${b.dataset.j}.mp4`;v.setAttribute('aria-label',`The same recorded run, with a jump of ${b.dataset.j}`);if(ver)ver.textContent=say[b.dataset.j]||'';go(v)});
 (function f(){if(on&&v.duration)bar.style.width=v.currentTime/v.duration*100+'%';requestAnimationFrame(f)})()}

// ---- it asks
{const s=$('.ask .stage'),c=$('canvas',s),g=c.getContext('2d'),card=$('.card',s),box=$('.agent',s),note=$('strong',card),keys=$('.card-keys',card);const bg=new Image();bg.src='img/plate.jpg';
 const HZ=60,EDGE=430,FLOOR=527;let st,mode='idle',tape=[],snaps=[],taps=[],raf=0;const fresh=j=>({n:0,x:-70,y:FLOOR,vy:0,on:'board',j,sq:1,lie:0});
 // the whole simulation: one tick, one input
 const tick=(q,jump)=>{q.n++;q.sq+=(1-q.sq)*.2;if(q.on==='board'){q.x+=5.8;if(jump){q.on='air';q.vy=-q.j*1.55;q.sq=1.18}else if(q.x>EDGE+12){q.on='air';q.vy=0}}
  else if(q.on==='air'){q.x+=5.8;q.y+=q.vy;q.vy+=.262;if(q.vy>0){if(q.x>890&&q.x<1160&&q.y>=505){q.on='bun';q.y=520;q.sq=.8}else if(q.x>440&&q.x<862&&q.y>=592){q.on='pan';q.y=592;q.sq=.75}else if(q.x>=862&&q.x<=890&&q.y>=560||q.y>700){q.on='pan';q.x=Math.min(q.x,800);q.y=592}}}
  else if(q.on==='pan')q.lie=Math.min(1,q.lie+.09)};
 // the picture: the engine's own Bury, with two sticks for legs
 const me=new Image();me.src='img/toy.webp';const TH=172,stick=(g,x,a)=>{g.save();g.translate(x,-34);g.rotate(a);for(const [w,c] of [[7,'#7a4a17'],[4,'#EBC078']]){g.lineWidth=w;g.strokeStyle=c;g.beginPath();g.moveTo(0,0);g.lineTo(0,31);g.stroke()}g.restore()};
 const draw=(g,q)=>{g.drawImage(bg,0,0,1280,720);const run=q.n*.42;g.lineCap='round';
  if(q.on==='board'){g.fillStyle='rgba(70,22,6,.28)';g.beginPath();g.ellipse(q.x+34,q.y-2,46,7,-.06,0,7);g.fill()}
  g.save();if(q.on==='bun'){g.beginPath();g.rect(0,0,1280,470);g.rect(0,0,898,720);g.clip()}
  g.translate(q.x,q.y);if(q.lie){g.translate(-40*q.lie,-24*q.lie);g.rotate(1.45*q.lie)}g.scale(1/Math.sqrt(q.sq),q.sq);
  g.rotate(q.on==='board'?Math.sin(run)*.045:q.on==='air'?Math.max(-.1,Math.min(.32,.2+q.vy*.02)):0);if(q.on==='board')g.translate(0,-Math.abs(Math.sin(run))*5);
  const s=q.on==='board'?Math.sin(run)*.5:q.on==='air'?.75:.2;stick(g,-10,s);stick(g,12,-s*.7);const w=TH*me.width/me.height;if(w)g.drawImage(me,-w/2+2,-20-TH,w,TH);g.restore()};
 const idle=()=>{st=fresh(8);st.x=210;draw(g,st)};bg.onload=me.onload=()=>mode==='idle'&&idle();idle();
 let want=false;const jump=()=>{if(mode==='rec')want=true};
 c.addEventListener('pointerdown',jump);c.addEventListener('keydown',e=>{if(e.code==='Space'||e.code==='ArrowUp'){e.preventDefault();if(!e.repeat)jump()}});
 const roll=(j,ins,done)=>{cancelAnimationFrame(raf);let q=fresh(j),t0=performance.now(),n=0,end=0;(function f(now){const goal=Math.min(n+5,Math.floor((now-t0)/1000*HZ));while(n<goal){const hit=ins?ins.includes(n):want;want=false;if(!ins&&hit&&q.on==='board')taps.push(n);if(!ins&&n%4===0)snaps.push({...q});tick(q,hit);n++;if((q.on==='pan'||q.on==='bun')&&!end)end=n}draw(g,q);if(end&&n>end+38)done(q,n);else raf=requestAnimationFrame(f)})(t0)};
 const say=(t,k)=>{note.textContent=t;card.classList.remove('away');keys.innerHTML=k};const B=(a,t,p)=>`<button type="button" class="${p?'plain':'btn'}" data-ask="${a}">${t}</button>`;
 const act={rec(){box.hidden=true;taps=[];snaps=[];mode='rec';want=false;card.classList.add('away');c.focus({preventScroll:true});roll(5,null,q=>{mode='done';say(taps.length?'No. In the pan. A little heavier on the jump.':'You did not jump. That is a take too.',B('send','Send it')+B('rec','Do it again',1))})},
  skip(){mode='idle';say('Fair enough. It will ask again.',B('rec','Record'))},
  send(){card.classList.add('away');box.hidden=false;const i=$('.strip',box);i.replaceChildren(...Array.from({length:6},(_,k)=>{const m=document.createElement('canvas');m.width=320;m.height=180;const h=m.getContext('2d');h.scale(.25,.25);draw(h,snaps[Math.floor((k+.4)*snaps.length/6)]);return m}));
   $('pre',box).innerHTML=`<i>ticks</i> ${snaps.length*4}   <i>did</i> ${taps.length?`jump at tick ${taps[0]}`:'nothing'}   <i>end</i> in the pan\n<del>- pub const JUMP: f32 = 5.0</del>\n<ins>+ pub const JUMP: f32 = 8.0</ins>`;$('.row',box).innerHTML=B('fix','Run your take on the new code')},
  fix(){box.hidden=true;mode='fix';roll(8,taps,q=>{mode='idle';say(q.on==='bun'?"Same take, new code. That's lovely.":taps.length?'Same take, new code. You jumped early.':'Same take, new code. It still needs a jump.',B('rec','Record another'))})},again(){act.rec()}};
 s.addEventListener('click',e=>{const a=e.target.closest('[data-ask]')?.dataset.ask;if(a)act[a]()})}

// ---- the tape
{const T=JSON.parse($('#tape-data').textContent),s=$('.tape'),v=$('video',s),r=$('input',s),o=$('.scrub output',s),b=$('[data-tape]',s),tag=$('.tag',s),ans=$('.answer',s);let who=-1,drag=false;
 const row=t=>T.rows[Math.min(T.rows.length-1,Math.max(0,Math.round(t*15)))];
 const paint=()=>{const t=v.currentTime;if(!drag)r.value=t;r.style.setProperty('--v',t/30*100+'%');o.textContent=t>29.9?'now':`${(30-t).toFixed(1)} s ago`;
  if(who<0){tag.innerHTML='';ans.hidden=true;return}const q=row(t),[x,y,k]=q.slice(who*3,who*3+3),[a,w]=T.say[k].split('|');if(x<20||x>1260||y<20||y>700){tag.innerHTML='';ans.hidden=false;ans.style.cssText='left:3%;top:6%';ans.textContent='Out of the picture just now.';return}
  const L=x>640;tag.innerHTML=`<circle cx="${x}" cy="${y}" r="42" fill="none" stroke="#FFC22B" stroke-width="7"/>`;ans.hidden=false;ans.innerHTML=`<i>chose</i> ${a}\n<i>why</i>   <b>${w}</b>`;ans.style.cssText=`${L?`right:${(1280-x+58)/12.8}%`:`left:${(x+58)/12.8}%`};top:${Math.min(80,Math.max(3,(y-104)/7.2))}%`};
 const set=p=>{b.textContent=p?'Stop':'Play';b.setAttribute('aria-pressed',p)};v.onplay=()=>set(true);v.onpause=()=>{set(false);paint()};v.onseeked=paint;v.onloadeddata=paint;
 b.onclick=()=>{if(v.paused){if(v.currentTime>29.8)v.currentTime=0;go(v)}else v.pause()};
 r.oninput=()=>{drag=true;v.pause();v.currentTime=+r.value;r.style.setProperty('--v',r.value/30*100+'%');o.textContent=+r.value>29.9?'now':`${(30-r.value).toFixed(1)} s ago`};r.onchange=()=>{drag=false;paint()};
 $('.stage',s).addEventListener('click',e=>{const z=v.getBoundingClientRect(),x=(e.clientX-z.left)/z.width*1280,y=(e.clientY-z.top)/z.height*720,q=row(v.currentTime);let best=-1,d=130;for(let i=0;i<4;i++){const h=Math.hypot(q[i*3]-x,q[i*3+1]-y);if(h<d){d=h;best=i}}if(best<0&&who<0){b.click();return}who=best;v.pause();paint()});
 $$('.who button',s).forEach(k=>k.onclick=()=>{who=+k.dataset.p;v.pause();paint()});
 const start=()=>{v.currentTime=2};v.readyState?start():v.addEventListener('loadedmetadata',start,{once:true});who=1;onSee($('.stage',s),on=>{if(!on)v.pause()});(function f(){if(!v.paused)paint();requestAnimationFrame(f)})()}

// ---- the scale
{const s=$('.weigh'),n=$('.needle',s),pan=$('.pan',s),o=$('output',s);let load=0,x=0,vx=0;const c=[500,588];const turn=()=>n.setAttribute('transform',`translate(${c}) rotate(${x*15-150}) scale(1.38)`);turn();
 let live=false;const spin=()=>{if(live)return;live=true;(function f(){vx+=(load-x)*.045;vx*=.9;x+=vx;if(x<0){x=0;vx*=-.4}turn();if(Math.abs(vx)>.002||Math.abs(load-x)>.01)requestAnimationFrame(f);else{x=load;turn();live=false}})()};
 const home=t=>{t.style.translate='0px 0px';t.style.scale=1};
 const drop=t=>{const p=pan.getBoundingClientRect(),w=t.getBoundingClientRect();const [a,b]=(t.style.translate||'0px 0px').split(' ').map(parseFloat);const dx=p.left+p.width/2-(w.left+w.width/2),dy=p.bottom-w.bottom;
  if(t.dataset.mb){t.style.scale=Math.min(1,p.width*.8/t.offsetWidth);t.style.translate=`${(a||0)+dx}px ${(b||0)+dy}px`;t.dataset.on=1;load=+t.dataset.mb;vx+=.5;spin();o.textContent='12.5 MB. The game binary (ragball). Asset patties pack separately: 14.9 MB base.patty, 9 kB boot.patty.'}
  else{t.style.translate=`${(a||0)+dx}px ${(b||0)+dy-30}px`;vx+=.35;spin();setTimeout(()=>{home(t);t.classList.add('bounce');setTimeout(()=>t.classList.remove('bounce'),520)},430);o.textContent=`${t.dataset.name} is a development tool. It stays on the counter.`}};
 for(const t of $$('.thing',s)){let p0=null,m=false;t.addEventListener('pointerdown',e=>{const [a,b]=(t.style.translate||'0px 0px').split(' ').map(parseFloat);p0=[e.clientX-(a||0),e.clientY-(b||0),e.clientX,e.clientY];m=false;t.setPointerCapture(e.pointerId);t.classList.add('held')});
  t.addEventListener('pointermove',e=>{if(!p0)return;if(Math.hypot(e.clientX-p0[2],e.clientY-p0[3])>6)m=true;if(m)t.style.translate=`${e.clientX-p0[0]}px ${e.clientY-p0[1]}px`});
  const up=e=>{if(!p0)return;p0=null;t.classList.remove('held');if(!m)return;const p=pan.getBoundingClientRect();const inside=e.clientX>p.left-40&&e.clientX<p.right+40&&e.clientY<p.bottom+90;if(inside)drop(t);else{home(t);if(t.dataset.on){delete t.dataset.on;load=0;spin();o.textContent='Zero. It is a good scale.'}}};t.addEventListener('pointerup',up);t.addEventListener('pointercancel',up);
  t.addEventListener('click',()=>{if(m){m=false;return}if(t.dataset.on){delete t.dataset.on;home(t);load=0;spin();o.textContent='Zero. It is a good scale.'}else drop(t)})}}

// ---- plain text
{const F=JSON.parse($('#files').textContent),s=$('.files'),pre=$('pre',s),img=$('img',s),h=$('.hear',s),svg=$('svg',h);const alt={neon:'Neon Heights in Ragball, lit up during a goal',frost:'Frostbite Bowl in Ragball, snowy pines and ice shadows during a goal',meadow:'Meadow Park in Ragball, ragdolls with jetpacks scrambling in front of goal'};
 const esc=t=>t.replace(/&/g,'&amp;').replace(/</g,'&lt;');const color=t=>t.split('\n').map(l=>{const i=l.search(/(^|\s)# /);const a=i<0?l:l.slice(0,i),c=i<0?'':l.slice(i);return (/^\s*\[/.test(a)?`<strong>${esc(a)}</strong>`:esc(a))+(c?`<em>${esc(c)}</em>`:'')}).join('\n');
 const show=b=>{$$('[role=tab]',s).forEach(q=>q.setAttribute('aria-selected',q===b));const f=b.dataset.f,k=f.split('.')[0];pre.innerHTML=color(F[f]);pre.scrollTop=0;const snd=k==='ooh';h.hidden=!snd;img.hidden=snd;if(!snd){img.src=`img/${k}.jpg`;img.alt=alt[k]}};
 $$('[role=tab]',s).forEach(b=>b.onclick=()=>show(b));show($('[role=tab]',s));
 {const T=JSON.parse($('#tape-data').textContent),m=Math.max(...T.wave);svg.innerHTML=T.wave.map((p,i)=>`<rect x="${i*4}" y="${120-p/m*112}" width="2.8" height="${Math.max(3,p/m*224)}" rx="1.4"/>`).join('')}
 let a;$('.btn',h).onclick=()=>{a??=new Audio('audio/ooh.mp3');a.currentTime=0;a.play();const R=$$('rect',svg);(function f(){const k=a.currentTime/1.3*R.length;R.forEach((r,i)=>r.classList.toggle('on',i<k&&!a.ended));if(!a.ended)requestAnimationFrame(f)})()}}

$('.copy').onclick=async e=>{await navigator.clipboard.writeText('sausage new kitchen\ncd kitchen\nsausage dev');e.target.textContent='Copied';setTimeout(()=>e.target.textContent='Copy',1600)};
// ---- it checks that you left
{const n=$('.night');let t;onSee($('.night-pic'),on=>{clearTimeout(t);if(on)t=setTimeout(()=>n.classList.add('peek'),3800);else n.classList.remove('peek')})}

}
