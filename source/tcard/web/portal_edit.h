#pragma once

// The browser side of the formatting tools on the edit page (served as /edit.js).
//
// Without this script the edit page is a plain text area and nothing here applies. With it, a formatted note is edited
// in place: the tool buttons change the selected text, and the form posts the note as marked lines
// (core/card_portal_lines.h describes the grammar; TCard parses and validates them, this script is only a convenience).
// Formatting is never taken from pasted or dropped content: both arrive as text.
// A new dated rule shows the browser's clock; TCard stamps it with its own time when the note is saved.
// With only a caret, a tool sets the style of what is typed next, as in the TCard editor: a zero-width space holds the
// styled place until text arrives, and it is never part of what is posted.

namespace tcard_portal {

inline constexpr char kEditScript[] = R"js((function(){'use strict';
var f=document.querySelector('form.edit'),bar=f&&f.querySelector('div.tools'),ta=f&&f.querySelector('textarea');
if(!bar||!ta||!window.getSelection||!document.createRange)return;
var ed=document.createElement('div'),last=null,typing=null,scale=100,queued=false;
var pick=bar.querySelector('input[type=color]'),gauge=bar.querySelector('button[data-k=p]');
function field(n,v){var e=document.createElement('input');e.type='hidden';e.name=n;e.value=v;f.appendChild(e);return e;}
function two(n){return(n<10?'0':'')+n;}
function stop(){var d=new Date();return '\u2500\u2500 '+d.getFullYear()+'/'+two(d.getMonth()+1)+'/'+two(d.getDate())+' '+two(d.getHours())+':'+two(d.getMinutes())+':'+two(d.getSeconds())+' \u2500\u2500';}
function flags(x){var s={},i=0,c,m;while(i<x.length){c=x.charAt(i++);
if(c==='c'){s.c=x.substr(i,6).toUpperCase();i+=6;}
else if(c==='p'){m=/^\d+/.exec(x.substr(i));if(m){if(+m[0]!==100)s.p=+m[0];i+=m[0].length;}}
else if('bius'.indexOf(c)>=0)s[c]=1;}return s;}
function key(s){return(s.b?'b':'')+(s.i?'i':'')+(s.u?'u':'')+(s.s?'s':'')+(s.c?'c'+s.c:'')+(s.p&&s.p!==100?'p'+s.p:'');}
function parse(text){var out=[],rows=text.split('\n'),r,s,i,L,st,t,c,m,e;
for(r=0;r<rows.length;r++){s=rows[r];
if(s.substr(0,2)==='\\!'){out.push({raw:s,show:s.substr(2)});continue;}
if(s==='\\='){out.push({raw:s,show:stop()});continue;}
L={l:0,n:1,runs:[]};i=0;
if(s.substr(0,2)==='\\*'){L.l=1;i=2;}
else if((m=/^\\#(\d{1,4})\./.exec(s))){L.l=2;L.n=+m[1];i=m[0].length;}
st={};t='';
while(i<s.length){c=s.charAt(i);
if(c!=='\\'){t+=c;i++;continue;}
c=s.charAt(i+1);
if(c==='['){if(t)L.runs.push({t:t,s:st});t='';e=s.indexOf(']',i);if(e<0)e=s.length;st=flags(s.substring(i+2,e));i=e+1;continue;}
t+=c;i+=2;}
if(t)L.runs.push({t:t,s:st});out.push(L);}
return out;}
function write(lines){var rows=[],i,j,L,s,k,at,prev=null;
for(i=0;i<lines.length;i++){L=lines[i];
if(L.raw!==undefined){rows.push(L.raw);prev=null;continue;}
if(L.l===2&&prev&&prev.l===2)L.n=prev.n+1;
prev=L;s=L.l===1?'\\*':L.l===2?'\\#'+L.n+'.':'';at='';
for(j=0;j<L.runs.length;j++){k=key(L.runs[j].s);if(k!==at){s+='\\['+k+']';at=k;}s+=L.runs[j].t.replace(/\\/g,'\\\\');}
rows.push(s);}
return rows.join('\n');}
function draw(lines){var i,j,L,d,k,sp,s,dec;ed.textContent='';
for(i=0;i<lines.length;i++){L=lines[i];d=document.createElement('div');
if(L.raw!==undefined){d.className='lock';d.contentEditable='false';d.setAttribute('data-raw',L.raw);d.textContent=L.show||'\u00a0';ed.appendChild(d);continue;}
if(L.l){d.setAttribute('data-l',L.l);if(L.l===2)d.setAttribute('data-n',L.n);}
for(j=0;j<L.runs.length;j++){s=L.runs[j].s;k=key(s);
if(!k){d.appendChild(document.createTextNode(L.runs[j].t));continue;}
sp=document.createElement('span');sp.setAttribute('data-k',k);
if(s.b)sp.style.fontWeight='bold';if(s.i)sp.style.fontStyle='italic';
dec=(s.u?'underline ':'')+(s.s?'line-through':'');if(dec)sp.style.textDecoration=dec;
if(s.c)sp.style.color='#'+s.c;if(s.p)sp.style.fontSize=s.p+'%';
sp.textContent=L.runs[j].t;d.appendChild(sp);}
if(!d.firstChild)d.appendChild(document.createElement('br'));
ed.appendChild(d);}
if(!ed.firstChild){d=document.createElement('div');d.appendChild(document.createElement('br'));ed.appendChild(d);}}
)js" R"js(function read(sel){var lines=[],cur=null,pend=false,marks=[null,null];
function line(b){var a=b;cur={l:0,n:1,runs:[]};
while(a&&a!==ed&&!(a.getAttribute&&a.getAttribute('data-l')))a=a.parentNode;
if(a&&a!==ed){cur.l=+a.getAttribute('data-l')||0;cur.n=+a.getAttribute('data-n')||1;}
lines.push(cur);pend=false;}
function len(){var n=0,i;for(i=0;i<cur.runs.length;i++)n+=cur.runs[i].t.length;return n;}
function spot(node,k){var j;if(!sel)return;for(j=0;j<2;j++)if(!marks[j]&&sel[j].n===node&&sel[j].o===k)
marks[j]=cur&&!pend?{i:lines.length-1,o:len()}:{i:lines.length,o:0};}
function style(n,b){while(n&&n!==b&&n!==ed){if(n.getAttribute&&n.getAttribute('data-k')!==null)return flags(n.getAttribute('data-k'));n=n.parentNode;}return {};}
function add(t,s){var r=cur.runs[cur.runs.length-1];if(r&&key(r.s)===key(s))r.t+=t;else cur.runs.push({t:t,s:s});}
function walk(el,b){var c=el.firstChild,k=0,parts,p,j,base,n0,s;
for(;;k++){spot(el,k);if(!c)break;
if(c.nodeType===3){if(c.data){if(pend||!cur)line(b);base=len();
if(sel)for(j=0;j<2;j++)if(!marks[j]&&sel[j].n===c)marks[j]={i:lines.length-1,o:base+c.data.substring(0,sel[j].o).replace(/[\r\u200b]/g,'').length};
parts=c.data.replace(/[\r\u200b]/g,'').split('\n');s=style(c.parentNode,b);
for(p=0;p<parts.length;p++){if(p)line(b);if(parts[p])add(parts[p],s);}}}
else if(c.nodeType===1){
if(c.getAttribute('data-raw')!==null){cur=null;pend=false;lines.push({raw:c.getAttribute('data-raw'),show:c.textContent});}
else if(c.nodeName==='BR'){if(pend||!cur)line(b);pend=true;}
else if(/^(DIV|P|LI|UL|OL|H[1-6]|BLOCKQUOTE|PRE)$/.test(c.nodeName)){n0=lines.length;cur=null;pend=false;walk(c,c);if(lines.length===n0)line(c);cur=null;pend=false;}
else walk(c,b);}
c=c.nextSibling;}}
walk(ed,ed);
if(!lines.length)lines.push({l:0,n:1,runs:[]});
return {lines:lines,marks:marks};}
function size(L){var n=0,i;if(L.raw!==undefined)return 0;for(i=0;i<L.runs.length;i++)n+=L.runs[i].t.length;return n;}
function clamp(m,lines){if(!m)return null;if(m.i>=lines.length)return {i:lines.length-1,o:size(lines[lines.length-1])};
return {i:m.i,o:Math.min(m.o,size(lines[m.i]))};}
function copy(s){var o={},k;for(k in s)if(s[k])o[k]=s[k];return o;}
function each(lines,a,b,fn){var i,L,from,to,pos,out,j,r,x,y;
for(i=a.i;i<=b.i;i++){L=lines[i];if(L.raw!==undefined)continue;
from=i===a.i?a.o:0;to=i===b.i?b.o:1e9;pos=0;out=[];
for(j=0;j<L.runs.length;j++){r=L.runs[j];x=Math.max(from-pos,0);y=Math.min(to-pos,r.t.length);
if(y<=x)out.push(r);else{if(x>0)out.push({t:r.t.substring(0,x),s:r.s});out.push({t:r.t.substring(x,y),s:fn(copy(r.s))});if(y<r.t.length)out.push({t:r.t.substring(y),s:r.s});}
pos+=r.t.length;}
L.runs=out;}}
function near(L,o,after){var pos=0,j,r;if(L.raw!==undefined)return {};
for(j=0;j<L.runs.length;j++){r=L.runs[j];if(after?o<pos+r.t.length:o<=pos+r.t.length)return r.s;pos+=r.t.length;}
return L.runs.length?L.runs[L.runs.length-1].s:{};}
function locate(m){var d=ed.childNodes[m.i],w,n,left=m.o,lastNode=null;
if(!d)return null;if(d.getAttribute('data-raw')!==null)return {n:d,o:0};
w=document.createTreeWalker(d,4,null,false);
while((n=w.nextNode())){if(left<=n.data.length)return {n:n,o:left};left-=n.data.length;lastNode=n;}
return lastNode?{n:lastNode,o:lastNode.data.length}:{n:d,o:0};}
function apply(fn){var st=read(last?[last.a,last.b]:null),a=clamp(st.marks[0],st.lines),b=clamp(st.marks[1],st.lines),p,q,r,sel;
if(!a||!b)return;
if(fn(st.lines,a,b)===false)return;
draw(st.lines);p=locate(a);q=locate(b);if(!p||!q)return;
ed.focus();r=document.createRange();
try{r.setStart(p.n,p.o);r.setEnd(q.n,q.o);}catch(x){return;}
sel=window.getSelection();sel.removeAllRanges();sel.addRange(r);
last={a:{n:p.n,o:p.o},b:{n:q.n,o:q.o}};gaugeNow();}
function same(a,b){return a.i===b.i&&a.o===b.o;}
function restyle(fn,whole){apply(function(lines,a,b){var L,s,pos,out,j,r,x,done;
if(!same(a,b)){if(whole&&whole(lines,a,b)===false)return false;each(lines,a,b,fn);typing=null;return;}
L=lines[a.i];if(L.raw!==undefined)return false;
s=fn(copy(typing&&typing.i===a.i&&typing.o===a.o?typing.s:near(L,a.o,false)));
typing={i:a.i,o:a.o,s:s};pos=0;out=[];done=false;
for(j=0;j<L.runs.length;j++){r=L.runs[j];x=a.o-pos;
if(!done&&x<=r.t.length){if(x>0)out.push({t:r.t.substring(0,x),s:r.s});out.push({t:'\u200b',s:s});if(x<r.t.length)out.push({t:r.t.substring(x),s:r.s});done=true;}
else out.push(r);pos+=r.t.length;}
if(!done)out.push({t:'\u200b',s:s});
L.runs=out;a.o+=1;b.o=a.o;});}
function toggle(k){var all=true;restyle(function(s){if(all&&s[k])delete s[k];else s[k]=1;return s;},
function(lines,a,b){var any=false;each(lines,a,b,function(s){any=true;if(!s[k])all=false;return s;});return any;});}
function assign(k,v){restyle(function(s){if(v)s[k]=v;else delete s[k];return s;});}
function list(){apply(function(lines,a,b){var i,all=true,any=false;
for(i=a.i;i<=b.i;i++)if(lines[i].raw===undefined){any=true;if(lines[i].l!==1)all=false;}
if(!any)return false;
for(i=a.i;i<=b.i;i++)if(lines[i].raw===undefined)lines[i].l=all?0:1;});}
function rule(){apply(function(lines,a,b){lines.splice(b.i+1,0,{raw:'\\=',show:stop()});
if(b.i+2>=lines.length)lines.push({l:0,n:1,runs:[]});});}
function gaugeNow(){var st,a,b,s;queued=false;if(!gauge||!last)return;
st=read([last.a,last.b]);a=clamp(st.marks[0],st.lines);b=clamp(st.marks[1],st.lines);if(!a||!b)return;
s=typing&&same(a,b)&&typing.i===a.i&&typing.o===a.o?typing.s:near(st.lines[a.i],a.o,!same(a,b));
scale=s.p||100;gauge.textContent=scale+'%';}
function button(n){while(n&&n!==bar){if(n.nodeName==='BUTTON')return n;n=n.parentNode;}return null;}
function shut(){var m=bar.querySelectorAll('div.menu'),i;for(i=0;i<m.length;i++)m[i].hidden=true;}
function open(b,k){var m=bar.querySelector('div.menu[data-for="'+k+'"]'),was,items,i;if(!m)return;
was=!m.hidden;shut();if(was)return;
items=m.querySelectorAll('button[data-p]');for(i=0;i<items.length;i++)items[i].className=+items[i].getAttribute('data-p')===scale?'on':'';
m.hidden=false;m.style.top=(b.offsetTop+b.offsetHeight+2)+'px';
m.style.left=Math.max(0,Math.min(b.offsetLeft,bar.clientWidth-m.offsetWidth))+'px';}
ed.className='rich';ed.contentEditable='true';ed.spellcheck=false;
draw(parse(bar.getAttribute('data-m')||''));
ta.parentNode.insertBefore(ed,ta);ta.style.display='none';bar.removeAttribute('hidden');
/* The tool row stays at the top of the screen instead of the page header; with an on-screen keyboard the visible area moves inside the page, so it follows that. */
var head=document.querySelector('header'),vv=window.visualViewport;if(head)head.style.position='static';
function pin(){bar.style.top=Math.max(0,Math.round(vv.offsetTop))+'px';}
if(vv){vv.addEventListener('scroll',pin);vv.addEventListener('resize',pin);}
field('mbase',bar.getAttribute('data-b')||'');
var mt=field('mtext',''),mm=field('m','0');
document.addEventListener('selectionchange',function(){var s=window.getSelection(),r;
if(!s.rangeCount)return;r=s.getRangeAt(0);
if(!ed.contains(r.startContainer)||!ed.contains(r.endContainer))return;
last={a:{n:r.startContainer,o:r.startOffset},b:{n:r.endContainer,o:r.endOffset}};
if(!queued){queued=true;window.setTimeout(gaugeNow,0);}});
bar.addEventListener('mousedown',function(e){if(button(e.target))e.preventDefault();});
bar.addEventListener('click',function(e){var b=button(e.target),k,v;if(!b)return;e.preventDefault();
k=b.getAttribute('data-k');
if(k==='c'||k==='p'){open(b,k);return;}
shut();
if(b.getAttribute('data-c')!==null){v=b.getAttribute('data-c');if(v!=='?')assign('c',v);else if(pick)pick.click();return;}
if(b.getAttribute('data-p')!==null){v=b.getAttribute('data-p');
if(v==='?'){v=window.prompt(b.getAttribute('data-q')||'',String(scale));if(v===null)return;}
v=parseInt(v,10);if(v>=50&&v<=200)assign('p',v===100?0:v);return;}
if(k==='l')list();else if(k==='=')rule();else if(k)toggle(k);});
if(pick)pick.addEventListener('change',function(){var v=/^#([0-9a-fA-F]{6})$/.exec(pick.value);if(v)assign('c',v[1].toUpperCase());});
document.addEventListener('click',function(e){if(!bar.contains(e.target))shut();});
document.addEventListener('keydown',function(e){if(e.key==='Escape')shut();});
ed.addEventListener('keydown',function(e){var k;if(!(e.ctrlKey||e.metaKey)||e.altKey)return;k=(e.key||'').toLowerCase();
if(k==='b'||k==='i'||k==='u'){e.preventDefault();toggle(k);}});
ed.addEventListener('paste',function(e){var d=e.clipboardData||window.clipboardData,t=d?d.getData('text'):'';e.preventDefault();
if(t)document.execCommand('insertText',false,t.replace(/\r\n?/g,'\n'));});
ed.addEventListener('drop',function(e){e.preventDefault();});
ed.addEventListener('input',function(){var c=ed.firstChild,n=0,d;typing=null;
if(!c){d=document.createElement('div');d.appendChild(document.createElement('br'));ed.appendChild(d);return;}
for(;c;c=c.nextSibling){if(c.nodeType===1&&c.getAttribute('data-l')==='2'){n=n?n+1:(+c.getAttribute('data-n')||1);c.setAttribute('data-n',n);}else n=0;}});
f.addEventListener('submit',function(){mt.value=write(read(null).lines);mm.value='1';ta.disabled=true;if(f.elements.base)f.elements.base.disabled=true;});
})();
)js";

}
