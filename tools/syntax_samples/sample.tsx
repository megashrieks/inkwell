"use client"

import * as React from "react"
import type { ReactNode } from "react"

interface CardProps extends React.ComponentProps<"div"> {
  title: string
  footer?: ReactNode
  count: number
}

const sizes = { sm: "h-8", md: "h-10" } as const

export function Card({ title, footer, count, className, ...props }: CardProps) {
  const [open, setOpen] = React.useState<boolean>(false)
  const id = React.useId()

  React.useEffect(() => {
    if (!open) return
    const timeout = setTimeout(() => setOpen(false), 2000)
    return () => clearTimeout(timeout)
  }, [open])

  return (
    <div data-slot="card" className={className} {...props}>
      <h3 id={id} className="font-semibold">
        {title} ({count})
      </h3>
      {open ? <Details onClose={() => setOpen(false)} /> : null}
      <footer aria-labelledby={id}>{footer ?? "No footer"}</footer>
    </div>
  )
}

function Details<T extends object>({ onClose }: { onClose: () => void }) {
  return <button type="button" onClick={onClose}>Close</button>
}
