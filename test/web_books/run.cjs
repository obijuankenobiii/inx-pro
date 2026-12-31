// Run with Playwright installed: node test/web_books/run.cjs.
// Optional PLAYWRIGHT_MODULE and CHROMIUM_PATH select an existing installation.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const http = require('node:http');
const vm = require('node:vm');
const os = require('node:os');
const {spawnSync} = require('node:child_process');
const {chromium} = require(process.env.PLAYWRIGHT_MODULE || 'playwright');
const root = path.resolve(__dirname, '../..');
const JSZip = require(path.join(root, 'data/js/jszip.min.js'));
function embedded(name) {
  const header = fs.readFileSync(path.join(root, 'src/network/html', name), 'utf8');
  const match = header.match(/R"(\w+)\(([\s\S]*)\)\1";/);
  assert(match, 'Generated raw string missing: ' + name);
  return match[2];
}
async function main() {
  const generated = spawnSync('python3', ['scripts/build_html.py'], {cwd:root, encoding:'utf8'});
  assert.equal(generated.status, 0, generated.stderr);
  const script = embedded('EpubPageJs.generated.h');
  assert.equal(script, fs.readFileSync(path.join(root, 'data/js/epub_page.js'), 'utf8'));
  new vm.Script(script);
  const brokenRoot = fs.mkdtempSync(path.join(os.tmpdir(), 'inx-books-invalid-'));
  try {
    fs.mkdirSync(path.join(brokenRoot, 'data/js'), {recursive:true});
    for(const name of ['inx_font_pack.js','jszip.min.js','epub_page.js','files_page.js','qr_creator_logo.min.js'])
      fs.copyFileSync(path.join(root,'data/js',name),path.join(brokenRoot,'data/js',name));
    fs.writeFileSync(path.join(brokenRoot,'data/js/epub_page.js'),'function broken( {');
    const rejected=spawnSync('python3',[path.join(root,'scripts/build_html.py')],
      {cwd:root,env:{...process.env,PLATFORMIO_PROJECT_DIR:brokenRoot},encoding:'utf8'});
    assert.notEqual(rejected.status,0,'Generator must reject broken JavaScript');
    assert(!fs.existsSync(path.join(brokenRoot,'src/network/html/EpubPageJs.generated.h')));
  } finally {fs.rmSync(brokenRoot,{recursive:true,force:true});}
  let html = embedded('EpubPageHtml.generated.h');
  // Include the same search/view toolbar inserted by the firmware shell.
  const serverSource = fs.readFileSync(path.join(root, 'src/network/LocalServer.cpp'), 'utf8');
  const toolbar = serverSource.match(/const String toolbar = (".*");/)[1];
  html = html.replace('<div id=file-table>', JSON.parse(toolbar) + '<div id=file-table>');
  const items = new Map([
    ['/', [{name:'Fiction',isDirectory:true,size:0}, {name:'Existing & available.epub',size:100},
      {name:'notes.txt',size:10}, {name:'fonts',isDirectory:true}, {name:'sleep',isDirectory:true}]],
    ['/Fiction', [{name:'Nested book.epub',size:100}]]
  ]);
  const uploads = [], requests = [], errors = [];
  const server = http.createServer(async(req,res) => {
    try {
      const url = new URL(req.url,'http://localhost');
      if(url.pathname === '/epub') {res.setHeader('Content-Type','text/html'); return res.end(html);}
      if(url.pathname === '/js/epub_page.js') {res.setHeader('Content-Type','text/javascript'); return res.end(script);}
      if(url.pathname === '/js/jszip.min.js') {res.setHeader('Content-Type','text/javascript');return res.end(embedded('JsZipMinJs.generated.h'));}
      if(url.pathname === '/api/files') {
        const folder=url.searchParams.get('path') || '/';requests.push(folder);
        res.setHeader('Content-Type','application/json');return res.end(JSON.stringify(items.get(folder)||[]));
      }
      if(url.pathname === '/upload') {
        const chunks=[];for await(const chunk of req) chunks.push(chunk);
        const body=Buffer.concat(chunks), headEnd=body.indexOf('\r\n\r\n');
        const filename=body.subarray(0,headEnd).toString().match(/filename="([^"]+)"/)[1];
        const boundary=req.headers['content-type'].match(/boundary=(.*)$/)[1];
        const end=body.lastIndexOf(Buffer.from('\r\n--'+boundary));
        const archive=await JSZip.loadAsync(body.subarray(headEnd+4,end));
        assert.equal(await archive.file('mimetype').async('string'),'application/epub+zip');
        assert(archive.file('OPS/cover.jpg'),'JPEG cover must survive optimization');
        const folder=url.searchParams.get('path') || '/';
        if(folder==='/Fiction')assert(archive.file('META-INF/thumbnail.jpg'),'Thumbnail toggle must run the cover matcher');
        uploads.push({folder,filename});items.get(folder).push({name:filename,size:body.length});
        res.setHeader('Content-Type','application/json');return res.end('{"success":true}');
      }
      res.statusCode=404;res.end('not found');
    } catch(error) {errors.push(error);res.statusCode=500;res.end(error.message);}
  });
  await new Promise(resolve=>server.listen(0,'127.0.0.1',resolve));
  const base='http://127.0.0.1:'+server.address().port;
  const browser=await chromium.launch({headless:true,...(process.env.CHROMIUM_PATH?{executablePath:process.env.CHROMIUM_PATH}:{})});
  try {
    const page=await browser.newPage();
    page.on('pageerror',error=>errors.push(error));
    await page.route('https://fonts.googleapis.com/**',route=>route.abort());
    await page.route('https://fonts.gstatic.com/**',route=>route.abort());
    await page.goto(base+'/epub');
    await page.locator('.book-card').waitFor();
    assert.match(await page.locator('#file-table').innerText(),/Existing & available/);
    assert.equal(await page.locator('.folder-card').count(),1);
    assert.match(await page.locator('#folder-summary').innerText(),/1 folder\(s\), 1 book\(s\)/);
    await page.locator('#inx-list-view-btn').click();
    await page.locator('.epub-file').waitFor();
    await page.locator('#inx-book-search').fill('unmatched');
    await page.waitForFunction(()=>!document.querySelector('.epub-file'));
    await page.locator('#inx-book-search').fill('');
    await page.locator('.epub-file').waitFor();
    const zip=new JSZip();zip.file('mimetype','application/epub+zip');zip.file('chapter.xhtml','<html><p>Fixture</p></html>');
    const jpeg=await page.evaluate(async()=>{
      const canvas=document.createElement('canvas');canvas.width=32;canvas.height=48;
      const context=canvas.getContext('2d');context.fillStyle='#fff';context.fillRect(0,0,32,48);
      context.fillStyle='#111';context.fillRect(4,4,24,8);
      return Array.from(new Uint8Array(await (await new Promise(resolve=>canvas.toBlob(resolve,'image/jpeg'))).arrayBuffer()));
    });
    zip.file('OPS/cover.jpg',Buffer.from(jpeg));
    const buffer=await zip.generateAsync({type:'nodebuffer'});
    const payload=name=>({name,mimeType:'application/epub+zip',buffer});
    const uploaded=async count=>page.waitForFunction(n=>document.getElementById('upload-status-text').textContent==='Import complete'&&document.querySelectorAll('.epub-file').length===n,count);
    const chooserPromise=page.waitForEvent('filechooser');
    await page.getByText('Add Books',{exact:true}).click();
    await (await chooserPromise).setFiles(payload('Picked.epub'));
    await uploaded(2);
    const drop=async(selector,name)=>{
      const data=await page.evaluateHandle(({bytes,name})=>{const d=new DataTransfer();d.items.add(new File([Uint8Array.from(bytes)],name,{type:'application/epub+zip'}));return d;},{bytes:Array.from(buffer),name});
      await page.locator(selector).dispatchEvent('drop',{dataTransfer:data});await data.dispose();
    };
    await drop('#epubDropzone','Dropped.epub');await uploaded(3);
    await page.locator('.import-options > summary').click();
    await page.locator('.optimizer-toggle-row .toggle-switch').click();
    assert(await page.locator('#epubGeneratePackagedThumbnailCheckbox').isChecked());
    await drop('.folder-row','Into folder.epub');
    await page.waitForFunction(()=>document.getElementById('upload-status-text').textContent==='Import complete');
    assert(!/JPEG optimization failed|Optimization failed|Device thumbnail failed/.test(await page.locator('#modalLog').innerText()));
    await page.locator('#inx-grid-view-btn').click();
    await page.locator('.folder-open').click();
    await page.getByText('Nested book',{exact:true}).waitFor();
    await page.getByText('Into folder',{exact:true}).waitFor();
    assert.deepEqual(uploads,[{folder:'/',filename:'Picked.epub'},{folder:'/',filename:'Dropped.epub'},{folder:'/Fiction',filename:'Into folder.epub'}]);
    assert(requests.includes('/')&&requests.includes('/Fiction'));
    assert.equal(errors.length,0,errors.map(String).join('\n'));
    console.log('Generated Books page: existing/folder listing, list/grid/search, picker/drop uploads, JPEG optimization, packaged thumbnails, refreshed listing and invalid-JS build rejection passed');
  } finally {await browser.close();await new Promise(resolve=>server.close(resolve));}
}
main().catch(error=>{console.error(error);process.exitCode=1;});
