// The gamepad page (app 1.36): what each button does, alone and with the safety button held. A map without a STOP
// or a safety button is refused; nothing moves and Home All / touch-off / Resume do nothing without the safety
// button. A fake gamepad (navigator.getGamepads) drives the page's own loop. Usage: node gamepad.js <page.html>
// https://github.com/Marioskiv/nanoels-cnc
// Copyright (c) 2026 Marioskiv - SPDX-License-Identifier: GPL-3.0-or-later
const { chromium } = require('playwright');
(async()=>{const b=await chromium.launch();const fails=[];let n=0;const ok=(c,w)=>{n++;if(!c)fails.push(w)};const errs=[];
 const p=await b.newPage({viewport:{width:1024,height:600}});p.on('pageerror',e=>errs.push(String(e)));
 await p.addInitScript(()=>{localStorage.setItem('h4look',JSON.stringify({lang:'en'}));
  // a fake standard gamepad the test sets button by button; requests are recorded
  window.FP={buttons:Array.from({length:17},()=>({pressed:false,value:0})),axes:[0,0,0,0],connected:true,mapping:'standard',id:'Fake pad'};
  navigator.getGamepads=()=>[window.FP];window.REQ=[];const f=window.fetch;window.fetch=(u,o)=>{window.REQ.push(String(u));return f(u,o)}});
 await p.goto('file://'+require('path').resolve(process.argv[2])+'?demo');await p.waitForTimeout(700);
 await p.evaluate(()=>{const o=window.post;window.post=(u,b)=>{window.REQ.push(String(u)+(b?'?'+b:''));return o(u,b)};const f=window.fetch;window.fetch=(u,x)=>{window.REQ.push(String(u));return f(u,x)};tab('settings');setShow('pad')});await p.waitForTimeout(200);
 // the default map: the LinuxCNC gamepad.hal layout
 let r=await p.evaluate(()=>[gp.map.l1[0],gp.map.options[0],gp.map.share[1],gp.map.down.join('|'),gpCheck(gp.map),document.querySelectorAll('.spage[data-sp=pad] select').length]);
 ok(r[0]=='enable'&&r[1]=='stop'&&r[2]=='home'&&r[3]=='fdn|z0'&&r[4]===''&&r[5]==36,'default map '+r);
 // refused: no STOP, no safety button, a second action on the safety button
 const set=(k,i,v)=>p.evaluate(([k,i,v])=>{const s=document.querySelector(`.spage[data-sp=pad] select[data-gb="${k}"][data-gi="${i}"]`);s.value=v;s.dispatchEvent(new Event('change',{bubbles:true}));return [JSON.stringify(gp.map[k]),$('gpBad').textContent]},[k,i,v]);
 r=await set('options',0,'');ok(r[0]=='["stop","stop"]'&&/STOP/.test(r[1]),'removing the only STOP refused '+r);
 r=await set('l1',0,'fast');ok(r[0]=='["enable",""]'&&/safety/.test(r[1]),'removing the safety button refused '+r);
 ok(await p.evaluate(()=>document.querySelector('.spage[data-sp=pad] select[data-gb="l1"][data-gi="1"]').disabled),'the safety button has no second action');
 // a change that is fine is kept (and survives a reload)
 r=await set('cross',1,'resume');ok(r[0]=='["","resume"]'&&r[1]==='','cross + safety = resume kept '+r);
 ok(await p.evaluate(()=>JSON.parse(localStorage.getItem('h4gamepad')).map.cross[1]=='resume'),'saved');
 // drive the fake pad
 const press=async(i,on)=>{await p.evaluate(([i,on])=>{FP.buttons[i]={pressed:on,value:on?1:0}},[i,on]);await p.waitForTimeout(80)};
 const reqs=()=>p.evaluate(()=>{const r=REQ.slice();REQ.length=0;return r.join(' ')});
 await reqs();
 await press(8,true);await press(8,false);ok(!/home/.test(await reqs()),'Share alone: no Home All');
 await press(0,true);await press(0,false);ok(!/resume/.test(await reqs()),'Cross alone: no Resume');
 await press(4,true);await press(8,true);await press(8,false);await press(0,true);await press(0,false);await press(13,true);await press(13,false);
 r=await reqs();ok(/do=home/.test(r)&&/do=resume/.test(r)&&/G10/.test(r),'with L1: Home All, Resume, touch-off Z0: '+r);
 await press(4,false);await press(13,true);await press(13,false);r=await reqs();ok(/code=146/.test(r)&&!/G10/.test(r),'D-pad down alone: feed -10 %: '+r);
 await press(9,true);await press(9,false);ok(/do=stop/.test(await reqs()),'Options: STOP');
 // sticks: nothing moves without the safety button; with it, the left stick moves Z
 await p.evaluate(()=>{FP.axes=[1,0,0,0]});await p.waitForTimeout(250);ok(!/\/jog\?x=0\.0&z=[1-9]/.test(await reqs()),'stick without safety: no move');
 await press(4,true);await p.waitForTimeout(250);r=await reqs();
 // app 1.80: the speed follows the stick gently (Smoothing 50 % = 0.3 s): it starts low and reaches 400 within ~1.5 s
 {const z=[...r.matchAll(/\/jog\?x=0\.0&z=([\d.]+)/g)].map(m=>+m[1]);ok(z.length>0&&z[0]>0&&z[0]<300&&z.every((v,i)=>i==0||v>=z[i-1]),'stick with safety: Z speeds up gently '+z)}
 await p.waitForTimeout(1500);r=await reqs();ok(/\/jog\?x=0\.0&z=(399\.\d|400\.0)/.test(r),'stick with safety: Z reaches the full speed '+r.slice(-120));
 // the right stick set to Z, the left one to nothing
 await p.evaluate(()=>{$('gpSL').value='';$('gpSL').dispatchEvent(new Event('change'));$('gpSR').value='z';$('gpSR').dispatchEvent(new Event('change'));FP.axes=[1,0,0,1]});
 await p.waitForTimeout(1800);r=await reqs();ok(/\/jog\?x=0\.0&z=(399\.\d|400\.0)/.test(r),'right stick moves Z when set so');
 await press(4,false);await p.evaluate(()=>{FP.axes=[0,0,0,0]});await p.waitForTimeout(400);ok(/\/jog\?x=0\.0&z=0\.0&c=0\.0/.test(await reqs()),'release: stop sent');
 // a stick let go (safety still held) stops at once, never smoothed: the next request is speed 0
 // (the request list is emptied and the stick moved in one step of the page: a loop tick between the two would send
 // the old speed and read as the first request after the change - the cause of a failure on GitHub, 2026-12-19)
 await press(4,true);await p.evaluate(()=>{FP.axes=[0,0,0,1]});await p.waitForTimeout(1200);
 await p.evaluate(()=>{REQ.length=0;FP.axes=[0,0,0,0]});await p.waitForTimeout(150);r=await reqs();
 ok(/^\/jog\?x=0\.0&z=0\.0&c=0\.0/.test((r.match(/\/jog\S*/)||[''])[0]),'stick let go: the very next request stops '+r.slice(0,80));
 // a reversal goes through 0 at once (no smoothed run on in the old direction)
 await p.evaluate(()=>{FP.axes=[0,0,0,1]});await p.waitForTimeout(1200);await p.evaluate(()=>{REQ.length=0;FP.axes=[0,0,0,-1]});await p.waitForTimeout(150);r=await reqs();
 ok(/^\/jog\?x=0\.0&z=-/.test((r.match(/\/jog\S*/)||[''])[0]),'reversal: the next request is already the other way '+r.slice(0,80));
 // Smoothing 0: the speed follows the stick at once, as before 1.80
 await p.evaluate(()=>{$('gpSM').value='0';$('gpSM').dispatchEvent(new Event('change'));FP.axes=[0,0,0,0]});await p.waitForTimeout(400);await reqs();
 await p.evaluate(()=>{REQ.length=0;FP.axes=[0,0,0,1]});await p.waitForTimeout(150);r=await reqs();ok(/^\/jog\?x=0\.0&z=400\.0/.test((r.match(/\/jog\S*/)||[''])[0]),'Smoothing 0: full speed at once '+r.slice(0,60));
 await p.evaluate(()=>{$('gpSM').value='50';$('gpSM').dispatchEvent(new Event('change'));FP.axes=[0,0,0,0]});await press(4,false);await p.waitForTimeout(400);await reqs();
 // hysteresis (right stick, dead zone 45 %): starts beyond 45 %, keeps moving at 43 %, stops below 42 %
 await press(4,true);await p.evaluate(()=>{FP.axes=[0,0,0,0.46]});await p.waitForTimeout(300);r=await reqs();ok(/z=[1-9]/.test(r),'46 %: moves '+r.slice(0,60));
 await p.evaluate(()=>{FP.axes=[0,0,0,0.43]});await p.waitForTimeout(250);r=await reqs();ok(/z=[1-9]/.test(r)&&!/z=0\.0/.test(r),'back to 43 %: still moves (hysteresis) '+r.slice(0,60));
 await p.evaluate(()=>{FP.axes=[0,0,0,0.41]});await p.waitForTimeout(250);r=await reqs();ok(/z=0\.0&c=0\.0/.test(r),'41 %: stops '+r.slice(0,60));
 await p.evaluate(()=>{FP.axes=[0,0,0,0.44]});await p.waitForTimeout(250);r=await reqs();ok(!/z=[1-9]/.test(r),'44 % from rest: does not start '+r.slice(0,60));
 // Centre sticks: a stick resting at 20 % is taken as the centre; refused while a stick is pushed
 await press(4,false);await p.evaluate(()=>{FP.axes=[0.2,0,0,-0.05]});await p.waitForTimeout(100);
 r=await p.evaluate(()=>{gpCentre();return [gp.ol,gp.or,$('gpCen').textContent,JSON.parse(localStorage.getItem('h4gamepad')).ol]});
 ok(r[0]==0.2&&r[1]==-0.05&&r[2]=='20 % / -5 %'&&r[3]==0.2,'Centre sticks '+r);
 await p.evaluate(()=>{FP.axes=[0.2,0,0,0.42]});await press(4,true);await p.waitForTimeout(300);r=await reqs();
 ok(/z=[1-9]/.test(r),'centred: the right stick at 42 % is 47 % from its rest (-5 %), beyond the dead zone 45 %: moves '+r.slice(0,60));
 await press(4,false);await p.evaluate(()=>{FP.axes=[0.9,0,0,0]});r=await p.evaluate(()=>{gpCentre();return [gp.ol,$('msg').textContent]});ok(r[0]==0.2&&/Let the sticks go/.test(r[1]),'Centre refused with a stick pushed '+r);
 // app 2.11: both ends of a stick that does not rest in the middle give the same (full) speed; so does one that ends at 95 %
 r=await p.evaluate(()=>{const o=[];for(const rest of [0,.1,-.1,.2])for(const end of [-1,1]){const v=gpCen(end,rest);o.push(gpDz(v,.35,null,gpReach(v,rest)))}
  o.push(gpDz(.95,.35,null,gpReach(.95,0)));return o});
 ok(r.length==9&&r.every((v,i)=>i==8?v==1:v==(i%2?1:-1)),'both ends of an off-centre stick: full speed '+r);
 await p.evaluate(()=>{FP.axes=[0,0,0,0];gp.ol=0;gp.or=0;gpSave()});await p.waitForTimeout(300);await reqs();
 // dead zones (app 1.49): a worn stick that rests at 40 % moves Z with the default 35 %; with 45 % it does not.
 // The indicator shows where the stick is, the dead zone, and green when it would move.
 await p.evaluate(()=>{$('gpSL').value='z';$('gpSL').dispatchEvent(new Event('change'));$('gpSR').value='x';$('gpSR').dispatchEvent(new Event('change'))});
 r=await p.evaluate(()=>[$('gpDL').value,$('gpDR').value,$('gpDT').value]);ok(r.join()=='35,45,5','dead zone defaults 35 / 45 / 5 % '+r);
 await p.evaluate(()=>{FP.axes=[0.4,0,0,0]});await press(4,true);await p.waitForTimeout(250);r=await reqs();
 ok(/\/jog\?x=0\.0&z=[1-9]/.test(r),'stick at 40 %, dead zone 35 %: Z moves '+r.slice(0,80));
 r=await p.evaluate(()=>{const a=$('gpAx').children[0];return [a.classList.contains('on'),a.querySelector('.v').textContent,a.querySelector('.m').style.left,a.querySelector('.dz').style.width]});
 ok(r[0]&&r[1]=='40%'&&r[2]=='70%'&&r[3]=='35%','indicator: left stick 40 %, marker at 70 %, dead zone 35 % wide, green '+r);
 await p.evaluate(()=>{$('gpDL').value='45';$('gpDL').dispatchEvent(new Event('change'))});await reqs();await p.waitForTimeout(300);r=await reqs();
 ok(!/\/jog\?x=0\.0&z=[1-9]/.test(r),'dead zone 45 %: the stick at 40 % does not move Z '+r.slice(0,80));
 r=await p.evaluate(()=>[$('gpAx').children[0].classList.contains('on'),JSON.parse(localStorage.getItem('h4gamepad')).dl]);ok(!r[0]&&r[1]==45,'indicator grey, 45 saved '+r);
 r=await p.evaluate(()=>{const e=$('gpDL');e.value='150';e.dispatchEvent(new Event('change'));const a=[gp.dl,e.value];e.value='0';e.dispatchEvent(new Event('change'));a.push(gp.dl);e.value='abc';e.dispatchEvent(new Event('change'));a.push(gp.dl);return a});
 ok(r[0]==90&&r[1]=='90'&&r[2]===0&&r[3]==35,'dead zone kept within 0 .. 90 %, empty = default '+r);
 await p.evaluate(()=>{$('gpDL').value='45';$('gpDL').dispatchEvent(new Event('change'));FP.axes=[0,0,0,0];FP.buttons[6]={pressed:true,value:0.5}});await p.waitForTimeout(100);
 r=await p.evaluate(()=>{const a=$('gpAx').children[2];return [a.querySelector('.v').textContent,a.classList.contains('on')]});ok(r[0]=='50%'&&r[1],'indicator: L2 half pressed '+r);
 await p.evaluate(()=>{FP.buttons[6]={pressed:false,value:0}});await press(4,false);await p.waitForTimeout(400);await reqs();
 // the app's own reading (H4 CNC app): h4AppPadAxes, and nothing when the pad is gone
 r=await p.evaluate(()=>{h4AppPadAxes(-0.2,0.5,0,1);const c=$('gpAx').children;const a=[c[0].querySelector('.v').textContent,c[1].classList.contains('on'),c[3].querySelector('.v').textContent];h4AppPadAxes();a.push(c[0].querySelector('.v').textContent);return a});
 ok(r.join()=='-20%,true,100%,-','app reading shown, "-" without a pad '+r);
 // Defaults brings the layout back
 await p.evaluate(()=>gpDefaults());r=await p.evaluate(()=>[gp.map.cross,gp.sl,gp.sr]);ok(r[0]===undefined,'defaults: Cross does nothing again '+r);ok(r[1]=='z'&&r[2]=='x','sticks back');
 // app 2.00: C's speed shown and set in degrees / s and chuck turns per minute (jog 400 mm/min, fast 1000)
 const cs=()=>p.evaluate(()=>[gp.c,$('gpC').value,$('gpCd').value,$('gpCr').value,$('gpCfd').textContent,$('gpCfr').textContent].map(String).join('|'));
 r=await cs();ok(r=='6|6|40|6.67|100|16.67','factor 6: 40 deg/s, 6.67 rpm, fast 100 deg/s '+r);
 await p.evaluate(()=>{$('gpCd').value='120';$('gpCd').dispatchEvent(new Event('input'))});r=await cs();
 ok(r=='18|18|120|20|300|50','120 deg/s typed: factor 18, 20 rpm, fast 300 deg/s = 50 rpm '+r);
 ok(await p.evaluate(()=>JSON.parse(localStorage.getItem('h4gamepad')).c==18),'the factor from deg/s is saved');
 await p.evaluate(()=>{$('gpCr').value='10';$('gpCr').dispatchEvent(new Event('input'))});r=await cs();ok(r=='9|9|60|10|150|25','10 rpm typed: factor 9, 60 deg/s '+r);
 await p.evaluate(()=>{$('gpC').value='6';$('gpC').dispatchEvent(new Event('change'))});r=await cs();ok(r=='6|6|40|6.67|100|16.67','factor 6 typed: back to 40 deg/s '+r);
 await p.evaluate(()=>{$('gpN').value='600';$('gpN').dispatchEvent(new Event('change'))});r=await cs();ok(r.split('|')[2]=='60','jog speed 600: C 60 deg/s '+r);
 await p.evaluate(()=>{$('gpN').value='400';$('gpN').dispatchEvent(new Event('change'))});
 await b.close();
 const all=fails.concat(errs.map(e=>'page error: '+e));all.forEach(f=>console.log('FAIL',f));
 console.log('gamepad: '+n+' checks, '+all.length+' failures');process.exit(all.length?1:0)})();
