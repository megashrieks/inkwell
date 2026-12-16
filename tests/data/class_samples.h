#pragma once
// Original compiler workloads. Mix panel arrangements, kinds of readout and surface
// treatments. Each axis changes the resting style as well as exercising selectors;
// this corpus also drives the light/dark style interning benchmark.
namespace iw::test_data {

#define IW_SAMPLE_SURFACES(row) \
  row, row " border-b odd:bg-muted", row " rounded-sm bg-card dark:ring-1", \
  row " ring-inset ring-2 focus-visible:ring-4", row " border-l-2 group-hover:bg-accent", \
  row " shadow-sm data-[state=open]:shadow-none", row " bg-primary/20 hover:bg-primary/50", \
  row " opacity-75 peer-checked:opacity-100",

#define IW_SAMPLE_READOUTS(layout) \
  IW_SAMPLE_SURFACES(layout " text-xs uppercase tracking-wide") \
  IW_SAMPLE_SURFACES(layout " tabular-nums text-right") \
  IW_SAMPLE_SURFACES(layout " font-mono truncate") \
  IW_SAMPLE_SURFACES(layout " text-lg font-bold md:text-xl") \
  IW_SAMPLE_SURFACES(layout " italic text-muted-foreground") \
  IW_SAMPLE_SURFACES(layout " underline underline-offset-2") \
  IW_SAMPLE_SURFACES(layout " whitespace-pre-line leading-tight") \
  IW_SAMPLE_SURFACES(layout " line-through decoration-dashed")

inline constexpr const char* class_samples[] = {
    // Composed workloads beyond the matrix: nested selectors, media, and
    // attributes on a different node, applied to parts of an instrument panel.
    "grid grid-cols-[3fr_2fr] gap-x-3 items-end @sm:gap-x-5 [&>*]:min-w-0",
    "font-medium tabular-nums text-right aria-[sort=ascending]:underline dark:focus-visible:ring-2",
    "absolute right-[9px] bottom-[3px] peer-checked:translate-x-px motion-reduce:translate-none",
    "overflow-auto border-l odd:bg-muted/50 group-data-[state=open]:max-w-full",
    "inline-flex items-baseline [&>svg]:size-3 data-[state=open]:[&>svg]:rotate-90",
    IW_SAMPLE_READOUTS("grid grid-cols-[3fr_2fr] gap-3")
    IW_SAMPLE_READOUTS("inline-flex items-center gap-px pl-[7px]")
    IW_SAMPLE_READOUTS("flex flex-wrap justify-between")
    IW_SAMPLE_READOUTS("absolute top-0 left-1/2 -translate-x-1/2")
    IW_SAMPLE_READOUTS("overflow-hidden max-w-[19rem]")
    IW_SAMPLE_READOUTS("block w-full py-3")
    IW_SAMPLE_READOUTS("relative flex flex-col gap-y-1")
    IW_SAMPLE_READOUTS("inline-block align-baseline px-2")
};

#undef IW_SAMPLE_READOUTS
#undef IW_SAMPLE_SURFACES
}  // namespace iw::test_data
