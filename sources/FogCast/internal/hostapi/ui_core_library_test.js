'use strict';
const test = require('node:test');
const assert = require('node:assert/strict');
const {createController, mount, MAX_PACKAGE_BYTES, MAX_MEDIA_BYTES, MAX_HARD_DISK_BYTES, MAX_VIDEO_PART_BYTES} = require('./ui_core_library.js');
const A = 'a'.repeat(64), B = 'b'.repeat(64), C = 'c'.repeat(64), M = 'd'.repeat(64);
const copy = value => JSON.parse(JSON.stringify(value));
const pkg = (id, core = 'fes.fixture') => ({package_id:id, descriptor:{core:{id:core, version:'1.0'}}});
const caps = id => ({package_id:id, source:'declared-contract', compatibility:'unknown',
  import_max_bytes:MAX_MEDIA_BYTES, media:[{role:'blob', min_bytes:1,max_bytes:32768,transport:'fixture-stream'}]});
const response = (value, status=200) => ({ok:status >= 200 && status < 300,status,json:async()=>copy(value)});
const deferred = () => { let resolve; const promise=new Promise(r=>{resolve=r;}); return {promise,resolve}; };
function fixture(options = {}) {
  const calls = [];
  const db = {packages:[pkg(A),pkg(B),pkg(C,'fes.other')], entries:[
    {game_id:'entry', title:'My title',core_id:'fes.fixture',package_id:A,media_id:M,media_role:'blob'}]};
  let override = () => undefined;
  const fetchImpl = async (path, options={}) => {
    calls.push({path,options});
    const intercepted=override(path,options);
    if (intercepted !== undefined) return intercepted;
    const method=options.method || 'GET';
    if (path === '/api/v1/library/video-parts') return response([]);
    if (path.endsWith('/video')) return response({game_id:'entry',package_id:db.entries[0].package_id,
      preferred_profile:'direct',effective_profile:'direct',builtin:true,choices:[{profile:'direct',label:'Direct',available:true},{profile:'scanlines',label:'Scanlines',available:false,reason:'No compatible build imported.'}]});
    if (path === '/api/v1/core-packages') {
      if (method==='POST') return response(pkg(B),201);
      return response({packages:db.packages});
    }
    if (path.endsWith('/media-capabilities')) return response(caps(path.split('/')[4]));
    if (path.endsWith('/compatibility')) return response({package_id:path.split('/')[4], compatible:false, target:'dev',state:'incompatible'});
    if (path === '/api/v1/core-media') return response({media_id:M,size:options.body.size},201);
    if (path === '/api/v1/library/core-entries') {
      if (method==='POST') {
        const body=JSON.parse(options.body);
        const value={...body,game_id:'new-entry',core_id:'fes.fixture'};
        db.entries.push(value); return response(value,201);
      }
      return response({entries:db.entries});
    }
    if (path.startsWith('/api/v1/library/core-entries/') && method==='PUT') {
      const body=JSON.parse(options.body), entry=db.entries[0];
      if (path.endsWith('/media')) Object.assign(entry,{media_id:body.media_id,media_role:body.media_role});
      else entry.package_id=body.package_id;
      return response(entry);
    }
    throw new Error('Unexpected endpoint '+path);
  };
  const changed=[];
  const controller=createController({fetchImpl,onCatalogChange:()=>changed.push(true),...options});
  return {controller,calls,db,changed,intercept(fn){override=fn;}};
}
for (const phase of ['fetch', 'body']) {
  test('deadline releases mutation lock during pending '+phase+' and ignores late success',async()=>{
    const f=fixture({requestTimeoutMs:20});
    await f.controller.open();
    await f.controller.selectPackage(A);
    const pending=deferred();
    let signal;
    f.intercept((path, options)=>{
      if (path !== '/api/v1/core-media') return undefined;
      signal=options.signal;
      return phase === 'fetch' ? pending.promise : {ok:true,json:()=>pending.promise};
    });
    const operation=f.controller.importMedia({name:'test.rom',size:32768});
    assert.equal(f.controller.snapshot().busy,true);
    await operation;
    assert.equal(signal.aborted,true);
    assert.equal(f.controller.snapshot().busy,false);
    assert.match(f.controller.snapshot().message,/timed out.*may already be saved.*nothing was retried/);
    assert.equal(f.controller.snapshot().media,null);
    assert.equal(f.controller.close(),true);
    const before=f.controller.snapshot();
    pending.resolve(phase === 'fetch' ? response({media_id:M,size:32768}) : {media_id:M,size:32768});
    await new Promise(resolve=>setImmediate(resolve));
    assert.deepEqual(f.controller.snapshot(),before);
    assert.equal(f.calls.filter(c=>c.path==='/api/v1/core-media').length,1);
    assert.deepEqual(f.changed,[]);
  });
}
test('empty/null inventories work without compatibility or lifecycle calls',async()=>{
  const f=fixture();
  f.intercept(path=>path==='/api/v1/core-packages'?response({packages:null}):
    path==='/api/v1/library/core-entries'?response({entries:null}):undefined);
  await f.controller.open();
  assert.deepEqual(f.controller.snapshot().entries,[]);
  assert.deepEqual(f.controller.snapshot().packages,[]);
  assert.equal(f.calls.length,4);
});
test('package import sends the original File body without Content-Length',async()=>{
  const f=fixture(); await f.controller.open();
  const file={name:'new.fcore',size:4096};
  await f.controller.importPackage(file);
  const call=f.calls.find(c=>c.options.method==='POST');
  assert.equal(call.path,'/api/v1/core-packages');
  assert.equal(call.options.body,file);
  assert.deepEqual(call.options.headers,{'Content-Type':'application/octet-stream'});
  assert.equal(call.options.redirect,'error');
  assert.equal(f.controller.snapshot().packageId,B);
  assert.equal(f.db.entries.length,1);
});
test('upload bounds and extension reject locally before POST',async()=>{
  const f=fixture(); await f.controller.open(); await f.controller.selectPackage(A);
  for (const file of [null,{name:'x.fcore',size:0},{name:'x.fcore',size:MAX_PACKAGE_BYTES+1},{name:'x.zip',size:1}])
    await f.controller.importPackage(file);
  for (const file of [null,{size:0},{size:MAX_MEDIA_BYTES+1}]) await f.controller.importMedia(file);
  assert.equal(f.calls.filter(c=>c.options.method==='POST').length,0);
});
test('media import shows digest/size but declared limits prevent selection or creation',async()=>{
  const f=fixture(); await f.controller.open(); await f.controller.selectPackage(A);
  const file={name:'big.rom',size:40000};
  await f.controller.importMedia(file);
  assert.deepEqual(f.controller.snapshot().media,{media_id:M,size:40000});
  await f.controller.createEntry('Too large');
  assert.match(f.controller.snapshot().message,/declared limits/);
  assert.equal(f.calls.filter(c=>c.path==='/api/v1/library/core-entries' && c.options.method==='POST').length,0);
  const upload=f.calls.find(c=>c.path==='/api/v1/core-media');
  assert.equal(upload.options.body,file);
  assert.deepEqual(upload.options.headers,{'Content-Type':'application/octet-stream'});
});
test('creates explicit package-only and media-backed entries, never launches',async()=>{
  for (const media of [false,true]) {
    const f=fixture(); await f.controller.open(); await f.controller.selectPackage(A);
    if(media) await f.controller.importMedia({size:32768});
    await f.controller.createEntry('<b>Title</b>');
    const call=f.calls.find(c=>c.path==='/api/v1/library/core-entries' && c.options.method==='POST');
    assert.deepEqual(JSON.parse(call.options.body),{title:'<b>Title</b>',package_id:A,
      ...(media?{media_role:'blob',media_id:M}:{})});
    assert.equal(f.changed.length,1);
    assert.ok(f.calls.every(c=>!c.path.includes('/session/')));
  }
});
test('same-core package selection uses observed expected ID; clear uses both expected IDs',async()=>{
  const f=fixture(); await f.controller.open(); await f.controller.selectEntry('entry');
  await f.controller.selectPackage(C);
  assert.equal(f.controller.snapshot().packageId,A);
  await f.controller.selectPackage(B); await f.controller.selectEntryPackage();
  const selection=f.calls.find(c=>c.options.method==='PUT');
  assert.deepEqual(JSON.parse(selection.options.body),{expected_package_id:A,package_id:B});
  await f.controller.clearEntryMedia();
  const clearing=f.calls.filter(c=>c.options.method==='PUT').at(-1);
  assert.deepEqual(JSON.parse(clearing.options.body),{expected_package_id:B,expected_media_id:M,media_role:'',media_id:''});
});
test('media selection sends current package/media CAS and imported digest',async()=>{
  const f=fixture(); f.db.entries[0].media_id='';
  await f.controller.open(); await f.controller.selectEntry('entry');
  await f.controller.importMedia({size:512}); await f.controller.selectEntryMedia();
  const call=f.calls.find(c=>c.options.method==='PUT');
  assert.deepEqual(JSON.parse(call.options.body),{expected_package_id:A,expected_media_id:'',media_role:'blob',media_id:M});
});
test('removable disk media uses the declared disk role and exact size',async()=>{
  const f=fixture(); f.db.entries[0].media_id='';
  f.intercept(path=>path.endsWith('/media-capabilities')?response({...caps(A),media:[{role:'disk',format:'apple2-dos-order',
    min_bytes:143360,max_bytes:143360,transport:'fes-computer-media-unit-v1',unit:0,extensions:['.dsk','.do']}]}):undefined);
  await f.controller.open(); await f.controller.selectEntry('entry');
  await f.controller.importMedia({size:143359}); await f.controller.selectEntryMedia();
  assert.match(f.controller.snapshot().message,/declared limits/);
  assert.equal(f.calls.filter(c=>c.options.method==='PUT').length,0);
  await f.controller.importMedia({size:143360}); await f.controller.selectEntryMedia();
  const call=f.calls.find(c=>c.options.method==='PUT');
  assert.deepEqual(JSON.parse(call.options.body),{expected_package_id:A,expected_media_id:'',media_role:'disk',media_id:M});
});
test('compatibility is unknown until explicit check and incompatible remains distinct',async()=>{
  const f=fixture(); await f.controller.open(); await f.controller.selectPackage(A);
  assert.equal(f.controller.snapshot().compatibility,null);
  assert.equal(f.calls.filter(c=>c.options.method==='POST').length,0);
  await f.controller.checkCompatibility();
  assert.equal(f.controller.snapshot().compatibility.compatible,false);
  assert.match(f.calls.at(-1).path,/compatibility$/);
});
test('conflict refreshes current selections without replaying mutation',async()=>{
  const f=fixture(); await f.controller.open(); await f.controller.selectEntry('entry');
  await f.controller.selectPackage(B);
  f.intercept((path,options)=>{
    if(options.method==='PUT') {
      f.db.entries[0].package_id=B;
      return response({error:{message:'stale selection'}},409);
    }
  });
  await f.controller.selectEntryPackage();
  assert.equal(f.calls.filter(c=>c.options.method==='PUT').length,1);
  assert.equal(f.controller.snapshot().entries[0].package_id,B);
  assert.match(f.controller.snapshot().message,/conflict.*not replayed/);
});
test('saved mutation then refresh failure is not described as rollback or retried',async()=>{
  const f=fixture(); await f.controller.open(); await f.controller.selectEntry('entry');
  await f.controller.selectPackage(B);
  let saved=false;
  f.intercept((path,options)=>{
    if(options.method==='PUT') { saved=true; return response({...f.db.entries[0],package_id:B}); }
    if(saved) return response({error:{message:'offline'}},503);
  });
  await f.controller.selectEntryPackage();
  assert.match(f.controller.snapshot().message,/may already be saved.*Refresh to confirm/);
  assert.equal(f.calls.filter(c=>c.options.method==='PUT').length,1);
});
test('network mutation failure is ambiguous and never retried',async()=>{
  const f=fixture(); await f.controller.open(); await f.controller.selectPackage(A);
  f.intercept((path,options)=>options.method==='POST'?Promise.reject(new Error('lost')):undefined);
  await f.controller.createEntry('Title');
  assert.match(f.controller.snapshot().message,/outcome unknown/);
  assert.equal(f.calls.filter(c=>c.options.method==='POST').length,1);
});
test('stale capability responses cannot overwrite a later package selection',async()=>{
  const f=fixture(); await f.controller.open();
  const pending=deferred();
  f.intercept(path=>path.includes(A+'/media-capabilities')?pending.promise:undefined);
  const first=f.controller.selectPackage(A);
  await f.controller.selectPackage(B);
  pending.resolve(response(caps(A))); await first;
  assert.equal(f.controller.snapshot().capabilities.package_id,B);
});
test('close invalidates pending inventory and overlapping refresh uses latest only',async()=>{
  const f=fixture(), pending=deferred();
  f.intercept(path=>path==='/api/v1/core-packages'?pending.promise:undefined);
  const first=f.controller.open();
  assert.equal(f.controller.close(),true);
  f.intercept(()=>undefined);
  await f.controller.open();
  pending.resolve(response({packages:[]})); await first;
  assert.equal(f.controller.snapshot().packages.length,3);
});
test('mutation locks selection, refresh, close and duplicate actions',async()=>{
  const f=fixture(); await f.controller.open(); await f.controller.selectPackage(A);
  const pending=deferred();
  f.intercept((path,options)=>options.method==='POST'?pending.promise:undefined);
  const action=f.controller.importMedia({size:4});
  assert.equal(f.controller.snapshot().busy,true);
  await f.controller.selectPackage(B); await f.controller.refresh(); await f.controller.createEntry('duplicate');
  assert.equal(f.controller.close(),false);
  assert.equal(f.controller.snapshot().packageId,A);
  assert.equal(f.calls.filter(c=>c.options.method==='POST').length,1);
  pending.resolve(response({media_id:M,size:4})); await action;
  assert.equal(f.controller.snapshot().busy,false);
});
test('unknown/malformed capability response fails closed for media selection',async()=>{
  const f=fixture(); await f.controller.open();
  f.intercept(path=>path.endsWith('/media-capabilities')?response({...caps(A),media:[{role:'blob',min_bytes:1,max_bytes:'unlimited'}]}):undefined);
  await f.controller.selectPackage(A);
  assert.equal(f.controller.snapshot().capabilities,null);
  assert.match(f.controller.snapshot().message,/Invalid declared/);
});

// mountPanel mounts the library panel on a fake DOM and returns its nodes.
function mountPanel(controller) {
  class Node {
    constructor() { this.hidden=true; this.open=false; this.listeners={}; this.children=[]; this.value=''; this.files=[]; }
    set textContent(value) { this.text=String(value); }
    get textContent() { return this.text; }
    set innerHTML(_) { throw new Error('unsafe DOM'); }
    replaceChildren(...children) { this.children=children; }
    addEventListener(name,fn) { this.listeners[name]=fn; }
    setAttribute() {}
    showModal() { this.open=true; }
    close() { this.open=false; }
    focus() {}
  }
  const ids=['open-core-library','core-library','core-library-close','core-library-refresh',
    'core-package-file','core-package-import','core-package-select','core-package-check','core-package-status',
    'core-media-file','core-media-drive','core-media-import','core-media-discard','core-media-status','core-entry-title',
    'core-entry-create','core-entry-select','core-entry-current','core-entry-package-save',
    'core-entry-media-save','core-entry-media-clear','core-blank-disk-name','core-blank-disk-geometry',
    'core-blank-disk','core-blank-disk-status','core-library-message','core-media-file-label',
    'core-disk-geometry-status','core-disk-cylinders','core-disk-heads','core-disk-sectors','core-disk-geometry-save','core-disk-geometry-infer'];
  ids.push('core-video-status','core-video-choices','core-video-profile','core-video-file','core-video-import','core-video-parts');
  const nodes=Object.fromEntries(ids.map(id=>[id,new Node()]));
  nodes['core-library'].querySelectorAll=()=>ids.filter(id=>!id.endsWith('status') && id!=='core-library').map(id=>nodes[id]);
  const document={getElementById:id=>nodes[id],createElement:()=>new Node()};
  mount(document,controller);
  return nodes;
}
test('mounted panel uses literal text, locks controls and filters same-core versions',async()=>{
  const f=fixture();
  f.db.entries[0].title='<img src=x onerror=alert(1)>';
  const nodes=mountPanel(f.controller);
  await f.controller.open(); await f.controller.selectEntry('entry');
  assert.ok(nodes['core-entry-select'].children[1].textContent.startsWith('<img'));
  assert.equal(nodes['core-package-select'].children.length,3);
  assert.match(nodes['core-video-status'].textContent,/Next launch: Direct \(built in\)/);
  assert.match(nodes['core-video-choices'].children[1].textContent,/Scanlines: Unavailable — No compatible build imported/);
  f.intercept(path=>path.endsWith('/video')?response({game_id:'entry',package_id:A,
    preferred_profile:'scanlines',effective_profile:'scanlines',builtin:false,part_id:M,choices:[{profile:'direct',label:'Direct',available:true},
      {profile:'scanlines',label:'Scanlines',available:false,reason:'Installed part failed integrity checks; launch requires repair.'}]}):undefined);
  await f.controller.selectEntry('entry');
  assert.match(nodes['core-video-status'].textContent,/Next launch: Unavailable — Scanlines/);
  assert.match(nodes['core-video-status'].textContent,/requires repair/);
  f.intercept(path=>path.endsWith('/video')?response({game_id:'entry',package_id:A,
    preferred_profile:'direct',effective_profile:'direct',builtin:false,choices:[
      {profile:'direct',label:'Direct',available:false,reason:'No matching part is installed for this exact core package.'},
      {profile:'scanlines',label:'Scanlines',part_id:M,available:true}]}):undefined);
  await f.controller.selectEntry('entry');
  assert.match(nodes['core-video-status'].textContent,/Next launch: Unavailable — Direct\./);
  assert.match(nodes['core-video-status'].textContent,/No matching part is installed/);
  assert.doesNotMatch(nodes['core-video-status'].textContent,/built in|undefined/);
  assert.match(nodes['core-video-choices'].children[1].textContent,/Scanlines: Available/);
  const pending=deferred();
  f.intercept((path,options)=>options.method==='POST'?pending.promise:undefined);
  const uploading=f.controller.importMedia({size:4});
  assert.equal(nodes['core-entry-title'].disabled,true);
  assert.equal(nodes['core-library-close'].disabled,true);
  pending.resolve(response({media_id:M,size:4})); await uploading;
  assert.equal(nodes['core-entry-title'].disabled,false);
  assert.equal(nodes['core-library-close'].disabled,false);
  f.controller.close();
  assert.equal(nodes['core-library'].hidden,true);
  assert.equal(nodes['core-library'].open,false);
});
test('video preference resolution shows fallback without selecting a substitute part',async()=>{
  const f=fixture();
  const fallback={game_id:'entry',package_id:A,preferred_profile:'scanlines',effective_profile:'direct',builtin:true,
    fallback_reason:'No compatible build for this exact package.',choices:[{profile:'direct',label:'Direct',available:true},
      {profile:'scanlines',label:'Scanlines',available:false,reason:'No compatible build imported.'}]};
  f.intercept(path=>path.endsWith('/video')?response(fallback):undefined);
  await f.controller.open(); await f.controller.selectEntry('entry');
  assert.deepEqual(f.controller.snapshot().video,fallback);
  assert.equal(f.calls.filter(c=>c.options.method==='PUT' || c.options.method==='POST').length,0);
  await f.controller.selectPackage(B);
  assert.equal(f.controller.snapshot().video,null);
  assert.match(f.controller.snapshot().videoMessage,/Select the package.*first/);
});
test('stale video response cannot replace another selected entry',async()=>{
  const f=fixture();
  f.db.entries.push({...f.db.entries[0],game_id:'second',package_id:B});
  await f.controller.open();
  const pending=deferred();
  f.intercept(path=>path==='/api/v1/library/core-entries/entry/video'?pending.promise:
    path==='/api/v1/library/core-entries/second/video'?response({game_id:'second',package_id:B,
      preferred_profile:'direct',effective_profile:'direct',builtin:true,choices:[]}):undefined);
  const first=f.controller.selectEntry('entry');
  await f.controller.selectEntry('second');
  pending.resolve(response({game_id:'entry',package_id:A,preferred_profile:'scanlines',effective_profile:'scanlines',part_id:M,builtin:false,choices:[]}));
  await first;
  assert.equal(f.controller.snapshot().entryId,'second');
  assert.equal(f.controller.snapshot().video.game_id,'second');
  assert.equal(f.controller.snapshot().video.effective_profile,'direct');
});
test('malformed or unavailable video projection cannot claim a confirmed output',async()=>{
  for (const value of [{game_id:'entry',package_id:B}, {game_id:'entry',package_id:A,preferred_profile:'direct',effective_profile:'crt',builtin:true,choices:[]},
    {game_id:'entry',package_id:A,preferred_profile:'scanlines',effective_profile:'scanlines',builtin:false,choices:[]}]) {
    const f=fixture(); await f.controller.open();
    f.intercept(path=>path.endsWith('/video')?response(value):undefined);
    await f.controller.selectEntry('entry');
    assert.equal(f.controller.snapshot().video,null);
    assert.match(f.controller.snapshot().videoMessage,/could not be confirmed/);
  }
});
test('video import uses explicit profile, bounded original file and read-only resolution',async()=>{
  const f=fixture(); await f.controller.open(); await f.controller.selectEntry('entry');
  const part={part_id:M,package_id:A,profile:'scanlines'};
  f.intercept((path,options)=>path==='/api/v1/library/video-parts/scanlines'?response(part):
    path==='/api/v1/library/video-parts'?response([part]):undefined);
  for (const [profile,file] of [['crt',{name:'x.fexp',size:4}],['direct',{name:'x.zip',size:4}],
    ['scanlines',{name:'x.fexp',size:MAX_VIDEO_PART_BYTES+1}]]) await f.controller.importVideoPart(profile,file);
  assert.equal(f.calls.filter(c=>c.options.method==='POST').length,0);
  const file={name:'scanlines.fexp',size:4096};
  await f.controller.importVideoPart('scanlines',file);
  const upload=f.calls.find(c=>c.options.method==='POST');
  assert.equal(upload.path,'/api/v1/library/video-parts/scanlines');
  assert.equal(upload.options.body,file);
  assert.deepEqual(upload.options.headers,{'Content-Type':'application/octet-stream'});
  assert.deepEqual(f.controller.snapshot().videoParts,[part]);
  assert.ok(f.calls.every(c=>!c.path.includes('/session/') && c.options.method!=='PUT'));
  assert.match(f.controller.snapshot().message,/Household preference and running session are unchanged/);
});
test('lost video-import response releases the lock and does not retry or claim an import',async()=>{
  const f=fixture({requestTimeoutMs:20}); await f.controller.open();
  const pending=deferred();
  f.intercept((path,options)=>options.method==='POST'?pending.promise:undefined);
  await f.controller.importVideoPart('direct',{name:'direct.fexp',size:4});
  assert.equal(f.controller.snapshot().busy,false);
  assert.match(f.controller.snapshot().message,/outcome unknown.*nothing was retried/);
  assert.deepEqual(f.controller.snapshot().videoParts,[]);
  assert.equal(f.calls.filter(c=>c.options.method==='POST').length,1);
  pending.resolve(response({part_id:M,package_id:A,profile:'direct'}));
  await new Promise(resolve=>setImmediate(resolve));
  assert.deepEqual(f.controller.snapshot().videoParts,[]);
});
test('systems exist before games and setup keeps source and exact ROM choice',async()=>{
 const calls=[];const row={library_source_id:'library-two',source_id:'source-two',core_id:'fes.sms',label:'Master System',system:'sms',standing:'supported',package_id:A,artifact_state:'installed'};
 const controller=createController({fetchImpl:async(path,opt={})=>{calls.push({path,opt});if(path==='/api/v1/core-catalog')return response({cores:[row,{...row,core_id:'fes.sg1000',standing:'experimental',package_id:'',artifact_state:'unproduced'}]});if(path==='/api/v1/core-packages')return response({packages:[pkg(A,'fes.sms')]});if(path==='/api/v1/library/core-entries')return response({entries:[]});if(path.includes('media-capabilities'))return response(caps(A));if(path.includes('/setup?'))return response({...row,roms:[{id:'sms-cart',role:'cartridge',source_size:32768,binding:'entry'}],entries:[],capabilities:caps(A)});if(path==='/api/v1/core-media')return response({media_id:M,size:opt.body.size});if(path==='/api/v1/core-catalog/entries')return response({source_id:'library-two',publication_source_id:'source-two',entry:{game_id:'sms-title',title:'Test',core_id:'fes.sms',package_id:A}});throw Error(path);}});
 await controller.open();assert.equal(controller.snapshot().cores.length,2);await controller.selectCore('source-two','fes.sms');
 await controller.importSetupROM('sms-cart',{size:16384});assert.equal(calls.filter(c=>c.path==='/api/v1/core-media').length,0);
 await controller.importSetupROM('sms-cart',{size:32768});await controller.createSetupEntry('Test');
 const req=JSON.parse(calls.find(c=>c.path==='/api/v1/core-catalog/entries').opt.body);assert.equal(req.source_id,'source-two');assert.deepEqual(req.roms,{'sms-cart':M});assert.equal(controller.snapshot().setupGame.source_id,'library-two');
 assert.ok(!calls.some(c=>c.path.includes('session')||c.path.includes('compatibility')));
});
test('Coleco setup binds the selected BIOS and cartridge to the new title',async()=>{
 const calls=[];const row={library_source_id:'library',source_id:'source',core_id:'fes.coleco',label:'Coleco',standing:'supported',package_id:A,artifact_state:'installed'};
 const controller=createController({fetchImpl:async(path,opt={})=>{
  calls.push({path,opt});
  if(path==='/api/v1/core-catalog')return response({cores:[row]});
  if(path==='/api/v1/core-packages')return response({packages:[pkg(A,'fes.coleco')]});
  if(path==='/api/v1/library/core-entries')return response({entries:[]});
  if(path.includes('media-capabilities'))return response(caps(A));
  if(path.includes('/setup?'))return response({...row,roms:[{id:'coleco-bios',role:'firmware',source_size:8192,binding:'entry'},{id:'coleco-cart',role:'cartridge',source_size:16384,binding:'entry'}]});
  if(path==='/api/v1/core-catalog/entries')return response({source_id:'library',publication_source_id:'source',entry:{game_id:'coleco-title',title:'Game',core_id:'fes.coleco',package_id:A}});
  throw Error(path);
 }});
 await controller.open();await controller.selectCore('source','fes.coleco');
 controller.chooseSetupROM('coleco-cart',M,16384);
 await controller.createSetupEntry('Game');assert.match(controller.snapshot().message,/Missing firmware/);
 assert.equal(calls.filter(c=>c.path==='/api/v1/core-catalog/entries').length,0);
 controller.chooseSetupROM('coleco-bios',B,8192);await controller.createSetupEntry('Game');
 const req=JSON.parse(calls.find(c=>c.path==='/api/v1/core-catalog/entries').opt.body);
 assert.deepEqual(req.roms,{'coleco-bios':B,'coleco-cart':M});
 assert.ok(calls.every(c=>c.path!=='/api/v1/library/firmware'));
});
test('offline catalog retains systems for browsing and blocks setup mutations',async()=>{
 let offline=false;const calls=[];const row={library_source_id:'library-one',source_id:'one',core_id:'fes.sg1000',label:'SG-1000',standing:'experimental',artifact_state:'unproduced'};
 const controller=createController({fetchImpl:async(path,opt={})=>{calls.push({path,opt});if(path==='/api/v1/core-packages')return response({packages:[]});if(path==='/api/v1/library/core-entries')return response({entries:[]});if(path==='/api/v1/core-catalog'){if(offline)throw Error('offline');return response({cores:[row]});}throw Error(path);}});
 await controller.open();await controller.selectCore('one','fes.sg1000');await controller.installCore();assert.equal(calls.filter(c=>c.opt.method==='POST').length,0);
 offline=true;await controller.refresh();assert.equal(controller.snapshot().cores[0].standing,'experimental');assert.equal(controller.snapshot().catalogOnline,false);await controller.installCore();await controller.createSetupEntry('test');assert.equal(calls.filter(c=>c.opt.method==='POST').length,0);
});
test('multiple same-size imported candidates require an explicit named choice',async()=>{
 const c=createController({fetchImpl:async(path)=>{
  if(path==='/api/v1/core-packages')return response({packages:[pkg(A,'fes.sg1000')]});if(path==='/api/v1/library/core-entries')return response({entries:[]});if(path==='/api/v1/core-catalog')return response({cores:[{library_source_id:'library',source_id:'source',core_id:'fes.sg1000',label:'SG-1000',standing:'supported',package_id:A,artifact_state:'installed'}]});if(path.includes('/setup?'))return response({library_source_id:'library',source_id:'source',core_id:'fes.sg1000',package_id:A,roms:[{id:'cart',role:'cartridge',source_size:16384,binding:'entry'}]});if(path.includes('media-capabilities'))return response(caps(A));throw Error(path);}});
 await c.open();await c.selectCore('source','fes.sg1000');await c.createSetupEntry('No choice');assert.match(c.snapshot().message,/Missing cartridge/);assert.deepEqual(c.snapshot().setupROMs,{});c.chooseSetupROM('cart',M,16384);assert.equal(c.snapshot().setupROMs.cart.media_id,M);c.chooseSetupROM('cart',B,16384);assert.equal(c.snapshot().setupROMs.cart.media_id,B);
});
test('inventory outage invalidates previously online guided setup',async()=>{
 let outage=false;let posts=0;const row={source_id:'publication',library_source_id:'library',core_id:'fes.sms',label:'SMS',standing:'supported',package_id:A,artifact_state:'installed'};
 const c=createController({fetchImpl:async(path,opt={})=>{if(opt.method==='POST'){posts++;return response({});}if(outage && path==='/api/v1/core-packages')throw Error('host offline');if(path==='/api/v1/core-packages')return response({packages:[pkg(A,'fes.sms')]});if(path==='/api/v1/library/core-entries')return response({entries:[]});if(path==='/api/v1/core-catalog')return response({cores:[row]});if(path.includes('media-capabilities'))return response(caps(A));if(path.includes('/setup?'))return response({...row,roms:[]});throw Error(path);}});
 await c.open();await c.selectCore('publication','fes.sms');outage=true;await c.refresh();assert.equal(c.snapshot().catalogOnline,false);await c.createSetupEntry('test');assert.equal(posts,0);
});
test('video inventory failure disables install and names the outage', async () => {
  const message = 'video part inventory is unavailable';
  const calls = [];
  const row = {library_source_id:'library', source_id:'source', core_id:'fes.coleco', label:'Coleco', system:'coleco', standing:'supported', package_id:A, artifact_state:'available', video_inventory_error:message};
  const controller = createController({fetchImpl: async (path, opt = {}) => {
    calls.push({path, opt});
    if (path === '/api/v1/core-packages') return response({packages: []});
    if (path === '/api/v1/library/core-entries') return response({entries: []});
    if (path === '/api/v1/library/video-parts') return response([]);
    if (path === '/api/v1/core-catalog') return response({cores: [row]});
    throw Error(path);
  }});
  class Node {
    constructor() { this.hidden = true; this.open = false; this.listeners = {}; this.children = []; this.value = ''; this.disabled = false; this.text = ''; }
    set textContent(value) { this.text = String(value); }
    get textContent() { return this.text; }
    set innerHTML(_) { throw new Error('unsafe DOM'); }
    replaceChildren(...children) { this.children = children; }
    addEventListener(name, fn) { this.listeners[name] = fn; }
    setAttribute() {}
    showModal() { this.open = true; }
    close() { this.open = false; }
    focus() {}
  }
  const ids = ['open-core-library','core-library','core-library-close','core-library-refresh',
    'core-package-file','core-package-import','core-package-select','core-package-check','core-package-status',
    'core-media-file','core-media-drive','core-media-import','core-media-discard','core-media-status','core-entry-title',
    'core-entry-create','core-entry-select','core-entry-current','core-entry-package-save',
    'core-entry-media-save','core-entry-media-clear','core-blank-disk-name','core-blank-disk-geometry',
    'core-blank-disk','core-blank-disk-status','core-library-message',
    'core-system-select','core-system-status','core-system-install','core-setup-create','core-setup-roms'];
  const nodes = Object.fromEntries(ids.map(id => [id, new Node()]));
  nodes['core-library'].querySelectorAll = () => ids.filter(id => !id.endsWith('status') && id !== 'core-library').map(id => nodes[id]);
  const document = {getElementById: id => nodes[id], createElement: () => new Node()};
  mount(document, controller);
  await controller.open();
  await controller.selectCore('source', 'fes.coleco');
  assert.match(nodes['core-system-status'].textContent, /video part inventory is unavailable/);
  assert.equal(nodes['core-system-install'].disabled, true);
  await controller.installCore();
  assert.equal(calls.filter(call => call.opt.method === 'POST').length, 0);
  assert.match(controller.snapshot().message, /video part inventory is unavailable/);
});
test('refresh and reopen keep uninstalled systems online and clear changed references',async()=>{
 let pid=A;let setupCalls=0;
 const c=createController({fetchImpl:async(path)=>{
  if(path==='/api/v1/core-packages')return response({packages:[]});
  if(path==='/api/v1/library/core-entries')return response({entries:[]});
  if(path==='/api/v1/core-catalog')return response({cores:[{library_source_id:'library',source_id:'source',core_id:'fes.sms',label:'SMS',standing:'supported',package_id:pid,artifact_state:'available'}]});
  if(path.includes('/setup?'))setupCalls++;
  throw Error(path);
 }});
 await c.open();await c.selectCore('source','fes.sms');await c.refresh();assert.equal(c.snapshot().catalogOnline,true);assert.equal(setupCalls,0);
 c.close();await c.open();assert.equal(c.snapshot().catalogOnline,true);
 pid=B;await c.refresh();assert.equal(c.snapshot().catalogOnline,true);assert.equal(c.snapshot().coreRef,null);assert.equal(c.snapshot().setup,null);
 await c.selectCore('source','fes.sms');assert.equal(c.snapshot().coreRef.package_id,B);
});
test('blank ST disk binds a title and stays pending for a new one', async () => {
  const disk = 'e'.repeat(64);
  const stCaps = id => ({package_id:id, source:'declared-contract', compatibility:'unknown', import_max_bytes:MAX_MEDIA_BYTES,
    media:[{role:'disk', format:'atari-st-floppy', min_bytes:737280, max_bytes:737280, transport:'st'}]});
  const f = fixture();
  f.db.packages[0] = pkg(A, 'fes.atari-st');
  f.db.entries[0] = {game_id:'entry', title:'Desk', core_id:'fes.atari-st', package_id:A};
  let posted;
  f.intercept((path, options) => {
    if (path.endsWith('/media-capabilities')) return response(stCaps(path.split('/')[4]));
    if (path === '/api/v1/library/atari-st-disks') {
      posted = JSON.parse(options.body);
      const entry = posted.bind ? {game_id:posted.game_id, title:'Desk', core_id:'fes.atari-st', package_id:posted.expected_package_id, media_role:'disk', media_id:disk} : undefined;
      if (entry) f.db.entries[0] = {...f.db.entries[0], media_id:disk, media_role:'disk'};
      return response({media_id:disk, size:737280, name:'WORK', tracks:80, heads:2, sectors:9, created:true, entry}, 201);
    }
    return undefined;
  });
  await f.controller.open();
  await f.controller.selectPackage(A);
  assert.match(await f.controller.createBlankDisk('bad/name', {tracks:80, heads:2, sectors:9}).then(s => s.message), /1–11/);
  assert.equal(posted, undefined);
  await f.controller.createBlankDisk('work', {tracks:80, heads:1, sectors:9});
  assert.match(f.controller.snapshot().message, /size this package admits/);
  const pending = await f.controller.createBlankDisk('work', {tracks:80, heads:2, sectors:9});
  assert.equal(pending.media.media_id, disk);
  assert.equal(posted.bind, undefined);
  assert.deepEqual(f.changed, []);
  await f.controller.selectEntry('entry');
  const bound = await f.controller.createBlankDisk('work', {tracks:80, heads:2, sectors:9});
  assert.equal(posted.bind, true);
  assert.equal(posted.expected_media_id, '');
  assert.equal(posted.game_id, 'entry');
  assert.equal(bound.entries.find(entry => entry.game_id === 'entry').media_id, disk);
  assert.match(bound.message, /drive A/);
  assert.deepEqual(f.changed, [true]);
});
test('hard-disk import outlasts the request deadline and shows its geometry',async()=>{
  const f=fixture({requestTimeoutMs:20});
  f.db.entries[0].disk_geometry={cylinders:512,heads:8,sectors_per_track:32};
  f.intercept((path,options)=>{
    if (path.endsWith('/media-capabilities')) return response({...caps(A),media:[{role:'hard-disk',min_bytes:1<<20,max_bytes:128<<20,
      transport:'fes-computer-ata-disk-window-v1',unit:0}]});
    if (path !== '/api/v1/core-media/hard-disk') return undefined;
    return new Promise(resolve=>setTimeout(()=>resolve(response({media_id:M,size:options.body.size,
      geometry_error:'the partition table was written for 255 heads and 63 sectors per track'},201)),60));
  });
  const nodes=mountPanel(f.controller);
  await f.controller.open(); await f.controller.selectEntry('entry');
  assert.match(nodes['core-entry-current'].textContent,/disk geometry override 512\/8\/32/);
  await f.controller.importMedia({size:16<<20});
  assert.match(f.controller.snapshot().message,/Media stored by digest/);
  assert.equal(f.calls.filter(c=>c.path==='/api/v1/core-media/hard-disk').length,1);
  assert.match(nodes['core-media-status'].textContent,/No disk geometry: the partition table was written for 255 heads/);
  f.intercept(path=>path==='/api/v1/core-media/hard-disk'?response({media_id:M,size:1<<20,
    geometry:{cylinders:2,heads:16,sectors_per_track:63}},201):undefined);
  await f.controller.importMedia({size:1<<20});
  assert.match(nodes['core-media-status'].textContent,/Disk geometry 2\/16\/63 \(cylinders\/heads\/sectors\) from its partition table\./);
});
test('host-drive picker opts into hard disks only for the selected package',async t=>{
  const previous=globalThis.FogCastStorage, picks=[];
  globalThis.FogCastStorage={pick:options=>picks.push(options)};
  t.after(()=>{globalThis.FogCastStorage=previous;});
  const f=fixture(), nodes=mountPanel(f.controller);
  f.intercept((path,options)=>{
    if(path.endsWith('/media-capabilities') && path.includes('/'+B+'/'))
      return response({...caps(B),media:[{role:'hard-disk',min_bytes:1<<20,max_bytes:128<<20,
        transport:'fes-computer-ata-disk-window-v1',unit:0}]});
    if(path==='/api/v1/core-media/hard-disk')return response({media_id:M,size:options.body.size},201);
    return undefined;
  });
  await f.controller.open(); await f.controller.selectPackage(A);
  nodes['core-media-drive'].listeners.click();
  assert.equal(picks.at(-1).purpose,'media');
  assert.equal(picks.at(-1).filePurpose,undefined);
  await f.controller.selectPackage(B);
  nodes['core-media-drive'].listeners.click();
  assert.equal(picks.at(-1).purpose,'media');
  assert.equal(picks.at(-1).filePurpose,'hard-disk');
  const stale=picks.at(-1);
  await f.controller.selectPackage(A);
  await stale.onSelect({name:'disk.img',size:1<<20});
  assert.equal(f.calls.filter(c=>c.options.method==='POST').length,0);
  assert.match(f.controller.snapshot().message,/Package or media route changed/);
  await f.controller.selectPackage(B);
  nodes['core-media-drive'].listeners.click();
  const disk={name:'disk.img',size:33*1024*1024};
  await picks.at(-1).onSelect(disk);
  assert.equal(f.calls.filter(c=>c.path==='/api/v1/core-media/hard-disk').at(-1).options.body,disk);
  await f.controller.selectPackage(A);
  nodes['core-media-drive'].listeners.click();
  assert.equal(picks.at(-1).filePurpose,undefined);
});
test('hard-disk entry shows the inferred geometry and overrides it through disk-geometry',async()=>{
  const f=fixture();
  const puts=[];
  f.intercept((path,options)=>{
    if (path.endsWith('/media-capabilities')) return response({...caps(A),media:[{role:'hard-disk',min_bytes:1<<20,max_bytes:128<<20,
      transport:'fes-computer-ata-disk-window-v1',unit:0}]});
    if (path==='/api/v1/core-media/hard-disk') return response({media_id:M,size:options.body.size,
      geometry:{cylinders:130,heads:16,sectors_per_track:63}},201);
    if (path.endsWith('/disk-geometry')) {
      const body=JSON.parse(options.body); puts.push(body);
      if (body.geometry) f.db.entries[0].disk_geometry=body.geometry; else delete f.db.entries[0].disk_geometry;
      return response(f.db.entries[0]);
    }
    return undefined;
  });
  const nodes=mountPanel(f.controller);
  await f.controller.open(); await f.controller.selectEntry('entry');
  assert.match(nodes['core-media-file-label'].textContent,/up to 2048 MiB/);
  // The entry still holds a blob: no geometry to set yet.
  assert.equal(nodes['core-disk-geometry-save'].disabled,true);
  assert.match(nodes['core-disk-geometry-status'].textContent,/Select an imported hard-disk image/);
  await f.controller.setDiskGeometry({cylinders:1,heads:1,sectors_per_track:1});
  assert.match(f.controller.snapshot().message,/Select a hard-disk image/);
  assert.equal(puts.length,0);
  const size=130*16*63*512;
  await f.controller.importMedia({size});
  await f.controller.selectEntryMedia();
  assert.equal(f.db.entries[0].media_role,'hard-disk');
  assert.equal(nodes['core-disk-geometry-save'].disabled,false);
  assert.equal(nodes['core-disk-geometry-infer'].disabled,true);
  assert.deepEqual([nodes['core-disk-cylinders'].value,nodes['core-disk-heads'].value,nodes['core-disk-sectors'].value],['130','16','63']);
  assert.match(nodes['core-disk-geometry-status'].textContent,/from the partition table\. Partition table implies 130\/16\/63\./);
  // Typing survives a re-render that changes nothing the fields come from.
  nodes['core-disk-cylinders'].value='260'; nodes['core-disk-heads'].value='8';
  await f.controller.refresh();
  assert.equal(nodes['core-disk-cylinders'].value,'260');
  nodes['core-disk-geometry-save'].listeners.click();
  await new Promise(resolve=>setTimeout(resolve,0));
  await f.controller.refresh();
  assert.deepEqual(puts[0],{expected_package_id:A,expected_media_id:M,geometry:{cylinders:260,heads:8,sectors_per_track:63}});
  assert.match(nodes['core-disk-geometry-status'].textContent,/override 260\/8\/63/);
  assert.match(nodes['core-entry-current'].textContent,/disk geometry override 260\/8\/63/);
  assert.equal(nodes['core-disk-geometry-infer'].disabled,false);
  // More sectors than the image holds never reaches the host.
  await f.controller.setDiskGeometry({cylinders:261,heads:8,sectors_per_track:63});
  assert.match(f.controller.snapshot().message,/more sectors than the image holds/);
  await f.controller.setDiskGeometry({cylinders:'x',heads:8,sectors_per_track:63});
  assert.match(f.controller.snapshot().message,/whole numbers/);
  assert.equal(puts.length,1);
  await f.controller.setDiskGeometry(null);
  assert.deepEqual(puts[1],{expected_package_id:A,expected_media_id:M,geometry:null});
  assert.match(f.controller.snapshot().message,/restored to the partition table/);
  assert.deepEqual([nodes['core-disk-cylinders'].value,nodes['core-disk-heads'].value],['130','16']);
  // Without this visit's import response the inferred geometry is unknown,
  // so the panel does not claim the image will launch.
  f.controller.discardMedia();
  assert.match(nodes['core-disk-geometry-status'].textContent,/^No override; the next launch infers geometry from the partition table and refuses the image if it cannot\./);
  assert.doesNotMatch(nodes['core-disk-geometry-status'].textContent,/Next launch uses/);
});
test('media label states the host limit of the selected route',async()=>{
  const f=fixture();
  const nodes=mountPanel(f.controller);
  await f.controller.open(); await f.controller.selectPackage(A);
  assert.equal(nodes['core-media-file-label'].textContent,'Media file (host storage up to '+(MAX_MEDIA_BYTES>>20)+' MiB; core limits may be smaller)');
  assert.equal(MAX_HARD_DISK_BYTES,2048*1024*1024);
});
