import {build} from 'esbuild';
import {readFile,writeFile} from 'node:fs/promises';
import {fileURLToPath} from 'node:url';

const root=fileURLToPath(new URL('../',import.meta.url));
const read=name=>readFile(new URL('../'+name,import.meta.url),'utf8');
// Resolve the same dynamic import as the online client directly to source.
// Bundling into one script keeps offline play working under file://.
const result=await build({
  absWorkingDir:root,entryPoints:['public/client.js'],write:false,bundle:true,
  platform:'browser',format:'iife',target:'es2020',minify:true,legalComments:'eof',
  plugins:[{name:'offline-renderer',setup(build){
    build.onResolve({filter:/^\.\/view-3d\.js$/},()=>({path:fileURLToPath(new URL('../src/view-3d.js',import.meta.url))}));
  }}]
});
const [html,css,license]=await Promise.all([read('public/index.html'),read('public/style.css'),read('node_modules/three/LICENSE')]);
const demo=html.replace('<link rel="stylesheet" href="/style.css">',()=>'<style>'+css+'</style>')
  .replace('<body>','<body class="offline">')
  .replace('YOUR NEXT RIVAL IS ONE CODE AWAY','OFFLINE MATCH')
  .replace('Create a match, share the room code,<br>and settle it in three minutes.','Choose a difficulty and match length to kick off.')
  .replace('<script type="module" src="/client.js"></script>',()=>
    '<!-- Three.js\n'+license+'-->\n<script>'+result.outputFiles[0].text.replace(/[ \t]+$/gm,'').replace(/^ +\t/gm,'\t')+'</script>');
await writeFile(new URL('../touchline-duel-demo.html',import.meta.url),demo);
console.log('Offline 3D match bundled.');
