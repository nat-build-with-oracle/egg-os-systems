import { SdCard, Band } from "../kit";
import { pictures } from "./files";

/** The picture that a chat or a post shows for a link to the page: 1200 x 630. `bun build.tsx share` makes it, a browser takes the photo. */
export function Share() {
  return (
    <Band tone="card" className="grid h-[630px] w-[1200px] grid-cols-[1fr_360px] items-center gap-12 py-0! px-16!">
      <div>
        <p className="text-3xl font-bold">Flow OS Pi</p>
        <p className="mt-5 text-[4.6rem] leading-[1.14] font-bold">One card turns a whole Pi into an orb</p>
        <p lang="th" className="mt-6 text-[1.9rem] leading-normal font-semibold">ไม่มี Linux · ฟังเสียง · เขียนภาษาไทยเองในเครื่อง</p>
      </div>
      <SdCard calm={pictures.calm} bright={pictures.flames}>
        <b className="block text-2xl font-normal">flow-os-pi.img</b>
      </SdCard>
    </Band>
  );
}
