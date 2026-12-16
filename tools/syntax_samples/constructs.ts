@Component({ selector: "app" })
class A extends B<C> { @Input() name: string; abstract foo(): void; get x() { return 1 } }
const re = /a\.b(c|d)\1[^\]x-]{2,3}\s?$/gimu
const s = "a\nb\"c" + 'x\'y' + `t\n${a}\``
new Map(); new Error("x"); Promise.resolve(); Math.max(1, 2); process.env.HOME; document.body; window.x
enum E { A = 1, B }
namespace N { export const x = 1 }
declare module "x" { }
export type { X } from "./x"
const f = x => x * 2, g = async y => y
/** @param {string} a the a @returns {number} */
const o = { foo() {}, get x() { return 1 }, async bar() {}, [k]: v, "q": 1, 2: 3, ...rest }
a?.b?.(); a!.b; label: for (;;) { break label }
switch (x) { case 1: break; default: }
import x, { y as z } from "z"; export * from "x"; export default function () {}
const id = <T,>(x: T): T => x
type U =
  | "a"
  | "b"
let v: Array<string> = [], w = v as unknown as string[]
function f2(this: Window, ...args: any[]): asserts args is string[] {}
x instanceof Y; typeof x === "undefined"; void 0; delete o.k; "k" in o
let n = 0b101, h = 0xFFn, e = 1e-3, d = .5, big = 1_000
if (a) { } else if (b) { }
foo.bar.baz(); foo["bar"](); this.x = super.y()
let q = a ? b : c
