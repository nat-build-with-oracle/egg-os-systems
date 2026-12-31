import { Band, ButtonLink, Columns, Commands, Compare, Footer, Header, Heading, Notes, Screen, SdCard, Steps, T, Timeline } from "../kit";
import { pictures } from "./files";
import { boards, file, first, foot, hero, inside, menu, notes, notesTitle, REPO, screens, steps, tryIt, WEB } from "./words";

export function Landing() {
  return (
    <>
      <Header name="Flow OS Pi" home="./" entries={menu} />
      <main>
        <Band tone="card" className="grid items-center gap-12 pt-4! lg:grid-cols-[1.2fr_1fr] lg:gap-16 lg:pt-6!">
          <div>
            <h1 className="text-[2.75rem] leading-[1.22] xs:text-5xl xs:leading-[1.2] sm:text-6xl sm:leading-[1.18] xl:text-[5.4rem] xl:leading-[1.16]"><T of={hero.title} /></h1>
            <p className="mt-7 max-w-xl text-xl leading-relaxed"><T of={hero.lead} /></p>
            <div className="mt-9 flex flex-wrap gap-3">
              <ButtonLink to={REPO} first><T of={hero.code} /></ButtonLink>
              <ButtonLink to={WEB}><T of={hero.web} /></ButtonLink>
            </div>
          </div>
          <SdCard calm={pictures.calm} bright={pictures.flames}>
            <b className="block text-xl font-normal sm:text-2xl">flow-os-pi.img</b>
            <span className="mt-1 block text-sm leading-relaxed text-base-content sm:text-base" data-theme="night">Raspberry Pi 4 Model B<br />Raspberry Pi 3 Model A+</span>
          </SdCard>
        </Band>

        <Band tone="night" id="card"><Steps steps={steps} /></Band>

        <Band tone="card" className="grid items-center gap-8 lg:grid-cols-[1.5fr_1fr] lg:gap-16">
          <h2 className="text-4xl leading-snug lg:text-5xl lg:leading-tight"><T of={first.title} /></h2>
          <div className="grid justify-items-start gap-6">
            <p className="text-lg"><T of={first.text} /></p>
            <ButtonLink to={file("FIRST-BOOT.md")} first><T of={first.button} /></ButtonLink>
          </div>
        </Band>

        <Band tone="paper">
          <Heading of={screens.title} />
          <div className="grid gap-x-7 gap-y-9 sm:grid-cols-3">
            <Screen picture={pictures.speaking} className="sm:col-span-3 lg:text-lg">{screens.speaking}</Screen>
            <Screen picture={pictures.voice}>{screens.voice}</Screen>
            <Screen picture={pictures.shell}>{screens.shell}</Screen>
            <Screen picture={pictures.panic}>{screens.panic}</Screen>
          </div>
        </Band>

        <Band tone="night" id="inside">
          <Heading of={inside.title} more={inside.note} />
          <Timeline moments={inside.moments} columns="md:grid-cols-[15fr_20fr_45fr_20fr]" />
          <div className="h-16" />
          <Heading of={inside.cores} />
          <Columns items={inside.jobs} />
        </Band>

        <Band tone="paper">
          <Heading of={boards.title} />
          <Compare names={boards.names} rows={boards.rows} />
        </Band>

        <Band tone="card" id="try">
          <Heading of={tryIt.title} />
          <div className="grid items-start gap-10 lg:grid-cols-[1fr_1.35fr] lg:gap-16">
            <div className="grid justify-items-start gap-6">
              <p className="text-lg"><T of={tryIt.web} /></p>
              <ButtonLink to={WEB} first><T of={hero.web} /></ButtonLink>
            </div>
            <div className="grid min-w-0 gap-5">
              <p className="text-lg"><T of={tryIt.linux} /></p>
              <Commands lines={tryIt.lines} />
            </div>
          </div>
        </Band>

        <Band tone="paper"><Heading of={notesTitle} /><Notes notes={notes} /></Band>
      </main>
      <Footer links={[{ to: REPO, name: "GitHub" }, { to: file("SSH.md"), name: "SSH.md" }, { to: file("LICENCES.md"), name: "LICENCES.md" }, { to: WEB, name: "Flow OS on the web" }]}>
        <p><T of={foot.licence} /></p>
        <p><T of={foot.not} /></p>
      </Footer>
    </>
  );
}
