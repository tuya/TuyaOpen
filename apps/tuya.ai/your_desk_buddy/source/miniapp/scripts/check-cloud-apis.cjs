const fs = require('node:fs');
const path = require('node:path');
const crypto = require('node:crypto');

function checkCloudApis(projectRoot, readFile = file => fs.readFileSync(file, 'utf8')) {
  const root = path.join(projectRoot, 'source/miniapp');
  const ts = require(path.join(root, 'node_modules/typescript'));
  const spec = JSON.parse(readFile(path.join(projectRoot, 'docs/api/official-api-index.json')));
  const contracts = JSON.parse(readFile(path.join(projectRoot, 'docs/api/cloud-sdk-contracts.json')));
  const metadata = JSON.parse(readFile(path.join(root, 'project.tuya.json')));
  const pkg = JSON.parse(readFile(path.join(root, 'package.json')));
  const sdk = JSON.parse(readFile(path.join(root, 'node_modules/@tuya-miniapp/cloud-api/package.json')));
  const lock = JSON.parse(readFile(path.join(root, 'package-lock.json')));
  const yarn = readFile(path.join(root, 'yarn.lock'));
  const official = new Set(spec.entries.map(item => item.name));
  const described = new Set(contracts.apis.map(item => item.name));
  const used = new Set(), errors = [], sourceFiles = new Set();
  const walkDirectory = dir => {
    for (const entry of fs.readdirSync(dir, {withFileTypes:true})) {
      const filename = path.join(dir, entry.name);
      if(entry.isDirectory()) walkDirectory(filename);
      else if(/\.tsx?$/.test(entry.name)) sourceFiles.add(filename);
    }
  };
  walkDirectory(path.join(root, 'src'));
  // The newly added adapter may be supplied by an in-memory staged reader.
  sourceFiles.add(path.join(root, 'src/api/panelClones.ts'));
  for (const filename of sourceFiles) {
    const source = ts.createSourceFile(filename, readFile(filename), ts.ScriptTarget.Latest, true);
    for (const declaration of source.statements) {
      if(!ts.isImportDeclaration(declaration)||!declaration.importClause?.namedBindings||!ts.isNamedImports(declaration.importClause.namedBindings))continue;
      const origin=declaration.moduleSpecifier.text;
      for(const binding of declaration.importClause.namedBindings.elements) {
        const name=(binding.propertyName||binding.name).text;
        if(origin==='@tuya-miniapp/cloud-api') {
          used.add(name);
          if(!official.has(name)||!described.has(name))errors.push('API is absent from the official contract: '+name);
        }
        if(origin==='@ray-js/ray'&&/AI2/.test(name))errors.push('Legacy AI2 native call remains: '+name);
      }
    }
    for(const diagnostic of source.parseDiagnostics)errors.push(ts.flattenDiagnosticMessageText(diagnostic.messageText,'\n'));
  }
  if(official.size!==64||spec.entries.length!==64)errors.push('Official 64-name catalogue changed');
  if(used.size!==26||described.size!==26)errors.push('Current API count differs from 26 documented methods');
  if(metadata.appid!=='ty7nndnvvjrcuxse5l')errors.push('Unexpected target AppID: '+metadata.appid);
  if(sdk.version!=='1.7.3'||pkg.dependencies['@tuya-miniapp/cloud-api']!==sdk.version||
    lock.packages[''].dependencies['@tuya-miniapp/cloud-api']!==sdk.version||
    lock.packages['node_modules/@tuya-miniapp/cloud-api'].version!==sdk.version||
    !yarn.includes('"@tuya-miniapp/cloud-api@1.7.3":'))errors.push('SDK and lock versions are inconsistent');
  for(const item of contracts.sourceIndex) {
    const digest=crypto.createHash('sha256').update(readFile(path.join(projectRoot,item.file))).digest('hex');
    if(digest!==item.sha256)errors.push('SDK contract source changed: '+item.file);
  }
  return {ok:errors.length===0,appId:metadata.appid,sdkVersion:sdk.version,officialApiNames:official.size,usedApiNames:[...used],errors};
}
module.exports={checkCloudApis};
if(require.main===module) {
  try { const result=checkCloudApis(path.resolve(__dirname,'../../..'));console.log(JSON.stringify(result,null,2));if(!result.ok)process.exitCode=1; }
  catch(error){console.error(error.message);process.exitCode=1;}
}
