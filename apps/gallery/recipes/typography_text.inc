inline Node* FieldNotes() {
  return el(Tag::Article, "",
      el(Tag::H1, "scroll-m-20 text-center text-4xl font-extrabold tracking-tight text-balance", "Field notes"),
      el(Tag::P, "text-xl text-muted-foreground", "A pocket guide to identifying tracks."),
      el(Tag::H2, "scroll-m-20 border-b pb-2 text-3xl font-semibold tracking-tight first:mt-0", "Along the river"),
      el(Tag::P, "leading-7 [&:not(:first-child)]:mt-6", "Record the width of each print under ",
            el(Tag::Code, "relative rounded bg-muted px-[0.3rem] py-[0.2rem] font-mono text-sm font-semibold",
                  "track_width"), "."),
      el(Tag::Blockquote, "mt-6 border-l-2 pl-6 italic", "One print is a shape. A trail tells you how it moved."),
      el(Tag::H3, "scroll-m-20 text-2xl font-semibold tracking-tight", "At the waterline"),
      el(Tag::H4, "scroll-m-20 text-xl font-semibold tracking-tight", "What to pack"),
      el(Tag::Ul, "my-6 ml-6 list-disc [&>li]:mt-2",
            el(Tag::Li, "", "A folding ruler"), el(Tag::Li, "", "A pencil and waterproof paper")),
      div("text-lg font-semibold", "Survey station 3"),
      el(Tag::Small, "text-sm leading-none font-medium", "East bank"),
      el(Tag::P, "text-sm text-muted-foreground", "Measurements taken after the morning tide."));
}
