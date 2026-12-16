import { useState } from "react"
import { Button } from "@/components/ui/button"

// A counter with a label and a reset button.
export function Counter({ initial = 0, label }) {
  const [count, setCount] = useState(initial)
  const items = ["a", "b", "c"]

  return (
    <div className="flex items-center gap-2" data-count={count}>
      <span>{label}: {count}</span>
      <Button
        variant="outline"
        size="sm"
        disabled={count >= 10}
        onClick={() => setCount((c) => c + 1)}
      >
        Add one
      </Button>
      {count > 0 && <button onClick={() => setCount(initial)}>Reset</button>}
      <ul>
        {items.map((item) => (
          <li key={item}>{item.toUpperCase()}</li>
        ))}
      </ul>
      <input type="text" value={label} readOnly />
      <>
        <p>Fragment &amp; text</p>
      </>
    </div>
  )
}

export default Counter
