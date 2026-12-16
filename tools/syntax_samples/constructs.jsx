const el = <Foo.Bar a b="1" c={2} {...d}>text &nbsp; {/* note */} more</Foo.Bar>
const el2 = <my-element data-x="y"></my-element>
function App() {
  return (
    <div
      className="x"
      onClick={() => {
        go()
      }}
    >
      {items.map((i) => <Item key={i} />)}
      {a < b ? "lt" : "ge"}
    </div>
  )
}
const t = cond ? <A /> : <B></B>
const cmp = a < b && c > d
