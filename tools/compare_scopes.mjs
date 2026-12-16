// Optional development tool. No package manifest, installation, or reference output in the project.
// In an external directory: npm install --prefix . --ignore-scripts <reference-package>@3.23.0
// node tools/compare_scopes.mjs <external package's dist/index.mjs> <path to syntax_probe executable>
// The module must export createHighlighter() and a scope grammar with tokenizeLine().
import { readFileSync, readdirSync } from "node:fs"
import { extname, join, resolve } from "node:path"
import { pathToFileURL, fileURLToPath } from "node:url"
import { execFileSync } from "node:child_process"

const [entry,probe] = process.argv.slice(2)
if (!entry || !probe) throw Error("expected <reference module> <native probe>")
const {createHighlighter} = await import(pathToFileURL(resolve(entry)))
const dir = fileURLToPath(new URL("./syntax_samples/",import.meta.url))
const langs = {c:"c",cpp:"cpp",rs:"rust",go:"go",js:"javascript",ts:"typescript",tsx:"tsx",jsx:"jsx",json:"json",py:"python",sh:"shellscript",html:"html",xml:"xml",css:"css",md:"markdown",diff:"diff"}
const oracle = await createHighlighter({langs:Object.values(langs),themes:[]})
// Resolve the most specific lexical scope first. Meta and source scopes are containers, not tokens.
const names = ["Text","Comment","Keyword","String","Constant","Entity","Variable","Tag","Regexp","RegexpEscape","Invalid","Deleted","Heading","Bold","Italic","Strike","Link","Url","Range"]
names.push("Type","Property","Punctuation","Attribute")
const rules = [
  [/^support\.type\.property-name|^meta\.object-literal\.key|^variable\.other\.property/,"Property"],
  [/^entity\.other\.attribute-name/,"Attribute"], [/^entity\.name\.type|^support\.type\.primitive/,"Type"],
  [/^comment\b/,"Comment"], [/^invalid\b/,"Invalid"], [/^markup\.deleted/,"Deleted"], [/^markup\.inserted/,"Tag"],
  [/^meta\.diff\.range/,"Range"], [/^markup\.heading|^entity\.name\.section/,"Heading"], [/^markup\.bold/,"Bold"],
  [/^markup\.italic/,"Italic"], [/^markup\.strikethrough/,"Strike"], [/^markup\.underline\.link/,"Url"],
  [/^string\.other\.link/,"Link"], [/^string\.regexp/,"Regexp"], [/^constant\.character\.escape.*regexp/,"RegexpEscape"],
  [/^support\.type\.property-name|^constant\b|^variable\.language|^support\.constant/,"Constant"],
  [/^entity\.name\.tag/,"Tag"], [/^entity\b|^support\.function|^support\.class|^support\.type/,"Entity"],
  [/^keyword\b|^storage\b/,"Keyword"], [/^variable\.parameter|^variable\.other\.readwrite\.shell/,"Variable"],
  [/^string\b|^markup\.inline\.raw/,"String"]
]
function category(scopes) {
  for (let i=scopes.length-1;i>=0;i--)
    for (const [re,name] of rules) if (re.test(scopes[i])) return names.indexOf(name)
  return 0
}
const totals = new Map()
for (const file of readdirSync(dir).sort()) {
  const ext=extname(file).slice(1), lang=langs[ext]; if (!lang) continue
  const path=join(dir,file), source=readFileSync(path,"utf8")
  const probeData=JSON.parse(execFileSync(resolve(probe),[ext,path],{encoding:"utf8"}))
  const want=new Uint8Array(Buffer.byteLength(source)), got=new Uint8Array(want.length)
  let offset=0, stack=null, previous=0
  for (const [from,to,type] of probeData.spans) {
    if (from<previous || to<=from || to>got.length || type>=names.length) throw Error("invalid span: "+file)
    got.fill(type,from,to); previous=to
  }
  const grammar=oracle.getLanguage(lang)
  for (const raw of source.split("\n")) {
    const line=raw.endsWith("\r")?raw.slice(0,-1):raw
    const scan=grammar.tokenizeLine(line,stack); stack=scan.ruleStack
    let pos=offset
    for (const t of scan.tokens) {
      const n=Buffer.byteLength(line.slice(t.startIndex,t.endIndex))
      want.fill(category(t.scopes),pos,pos+n); pos+=n
    }
    offset+=Buffer.byteLength(raw)+1
  }
  const r=totals.get(lang)??{bytes:0,match:0,both:0,want:0,got:0,work:0,ns:0,runs:0,alloc:0,diffs:{}}
  for(let i=0;i<want.length;i++){
    r.match+=want[i]===got[i]
    const a=i===0||want[i]!==want[i-1], b=i===0||got[i]!==got[i-1]
    r.both+=a&&b;r.want+=a;r.got+=b
    if(want[i]!==got[i]) { const key=names[want[i]]+":"+names[got[i]]; r.diffs[key]=(r.diffs[key]??0)+1 }
  }
  r.bytes+=got.length;r.work+=probeData.rounds*got.length;r.ns+=probeData.ns
  r.runs+=probeData.rounds*probeData.spans.length;r.alloc+=probeData.allocs;totals.set(lang,r)
}
console.log("language | byte match % | boundary F1 % | MB/s | ns/emitted run | heap calls | most frequent reference:native difference")
for (const [l,r] of totals) console.log([l,100*r.match/r.bytes,200*r.both/(r.want+r.got),1000*r.work/r.ns,r.ns/r.runs,r.alloc,Object.entries(r.diffs).sort((a,b)=>b[1]-a[1])[0]?.[0]??"none"].map(x=>typeof x==="number"?x.toFixed(2):x).join(" | "))
oracle.dispose()
