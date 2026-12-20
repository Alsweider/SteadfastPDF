import {readFileSync as fs,writeFileSync as write} from 'node:fs';
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { resolve, join } from 'node:path';
import {compileCatalog, readCatalog} from './helper/steadfast-catalog.mjs';
import {extractStringsToTranslate} from './trans-dl.ts';
// Rebuild the reviewed layer, never contact a service or run the upstream build.
const file = process.argv[2];
if (!file || process.argv.length !== 3) throw new Error("Usage: bun cmd/steadfast-import-26076.ts <extracted translations.txt>");
const bytes = fs(resolve(file));
const expected = "c2a083079e30b4efcdd1e09248fdc796321084e9604671cc0b9146e78d98621a";
assert.equal(createHash("sha256").update(bytes).digest("hex"), expected, "Not the verified SumatraPDF 26076 catalog");
const upstream = new TextDecoder("utf-8", { fatal: true }).decode(bytes);
process.chdir(join(import.meta.dir, ".."));
const candidate=readCatalog(compileCatalog(upstream,'AppTranslator: Empty\n'+'0'.repeat(40)+'\n').text).entries;
const rawBase = compileCatalog(fs('translations/upstream.txt','utf8'), fs('translations/overrides.txt','utf8')).text;
const base=readCatalog(rawBase).entries;
const keys=extractStringsToTranslate();
const codes=new Set([...base.values()].flatMap(m=>[...m.keys()]));
const perLang: Record<string,number>={}; const deferred: Record<string,number>={}; const deDeferred: Record<string,number>={};
const brand=/(?:sumatra\s*pdf|steadfast\s*pdf|sumatrapdfreader|apptranslator|kjkpubsf|sumatrapdf-data|sumatrapdf-settings)/iu;
const link=/(?:\b(?:https?|ftp):\/\/|(?:^|\W)www\.|\]\(|mailto:)/iu;
const tokens=(s:string)=>JSON.stringify(s.match(/\\(?:[nrt\\"]|x[0-9a-f]{2})|\{\w+\}|\$\{\w+\}|<[A-Z][A-Z0-9_]*>/gi)??[]);
const controls=/[\u0000-\u001F\u007F-\u009F\u202A-\u202E\u2066-\u2069\uFFFD]/u;
const amp=(s:string)=>JSON.stringify([(s.match(/&&/g)??[]).length,(s.replace(/&&/g,'').match(/&/g)??[]).length]);
const pct=(s:string)=>(s.match(/%/g)??[]).length;
const extra=/(?:\b[\w.-]+\.(?:exe|dll|cmd|bat|ps1)\b|\b[A-Z]:\\|(?:^|\s)--?[a-z][a-z-]+\b)/i;
const palette=/^([>@#$%&*=]) /;
const extraLink=/(?:\[[^\]]+\]\s*\[|<\/?[a-z][^>]*>|\b(?:javascript|data|file):\S)/i;
const skip=(k:string,v:string)=>{
 if(brand.test(k)||brand.test(v))return 'Branding';
 if(link.test(k)||link.test(v))return 'Links/Mark-up';
 if(extraLink.test(k)||extraLink.test(v))return 'Links/Mark-up';
 if(extra.test(k)||extra.test(v))return 'Technische Befehle/Pfade';
 if(palette.test(k)&&v.slice(0,2)!==k.slice(0,2))return 'Palettenmodus';
 if(tokens(k)!==tokens(v)||pct(k)!==pct(v))return 'Platzhalter/Escapes';
 if(controls.test(v))return 'Steuerzeichen';
 if(v.trim().length===0 || k.length===0)return 'Leertext';
 if(k.trim().toLocaleLowerCase()===v.trim().toLocaleLowerCase())return 'Unverändert Englisch';
 if(amp(k)!==amp(v))return 'Tastenkürzel';
 return '';
};
const staged=new Map<string,Map<string,string>>();
for(const k of keys) {
  for(const [code,val] of candidate.get(k)??[]){
    if(code==='en'||!codes.has(code)||base.get(k)?.has(code)||val===k)continue;
    const why=skip(k,val);
    if(why){deferred[why]=(deferred[why]??0)+1;if(code==='de')deDeferred[why]=(deDeferred[why]??0)+1;continue;}
    if(!staged.has(k))staged.set(k,new Map());
    staged.get(k)!.set(code,val);
    perLang[code]=(perLang[code]??0)+1;
  }
}
const header='AppTranslator: SumatraPDF 26076 import candidate\n1c576b61771ff371629493ea8e61dce0ec42f6a9\n';
const layer=header+[...staged].sort(([a],[b])=>a<b?-1:1).flatMap(([k,m])=>[':'+k,...[...m].sort(([a],[b])=>a<b?-1:1).map(([l,v])=>l+':'+v)]).join('\n')+'\n';
const merged = compileCatalog(rawBase, 'AppTranslator: Empty\n' + '0'.repeat(40) + '\n', layer).text;
const after=readCatalog(merged).entries;
const total=Object.values(perLang).reduce((a,b)=>a+b,0);
let added=0;
for(const [k,ls] of base)for(const [l,v] of ls)assert.equal(after.get(k)?.get(l),v);
for(const [k,ls] of after)for(const [l,v] of ls)if(!base.get(k)?.has(l)){assert.equal(staged.get(k)?.get(l),v);added++;}
assert.equal(total,added);
const existingCount=keys.reduce((a,k)=>a+[...(base.get(k)??[])].filter(([l])=>l!=='en').length,0);
const germanBase=keys.filter(k=>base.get(k)?.has('de')).length;
write('translations/upstream-26076-additions.txt', layer, 'utf8');
console.log(JSON.stringify({total,sourceKeys:staged.size,localeCount:Object.keys(perLang).length,existingCount,projectedCount:existingCount+total,potential:keys.length*codes.size,germanBase,addedGerman:perLang.de,remainingGerman:keys.length-germanBase-(perLang.de??0),deferred,deDeferred,values:[perLang.fr,perLang.es,perLang.it]},null,2));
