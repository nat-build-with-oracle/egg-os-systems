# The look of thClaws OS

Nat's yes, 29 December 2026: "เอา หน้าจอตามที่วาด ให้ white ทำเลย". The name on the monitor is **thClaws OS** (Nat, the same day). The folder stays `claw-pi`.
Each picture is 1280x720, one to one. The words in them are examples: model, tools, tokens and seconds have to be the real ones, or not there.

| Picture | When |
|---|---|
| [5-terminal-start](5-terminal-start.jpg) | **after the start**: this page comes first |
| [6-terminal-answer](6-terminal-answer.jpg) | the same page with orders. They scroll up, as in thClaws |
| [1-listening](1-listening.jpg), [2-thinking](2-thinking.jpg), [3-answer](3-answer.jpg), [4-muted](4-muted.jpg) | the page Flow. Only the newest order; a new sentence takes the place of the old one |
| [7-orb-with-lines](7-orb-with-lines.jpg) | the page Flow as soon as thClaws uses a tool: 3-answer with its lines at the top left |
| [8-words-live](8-words-live.jpg) | while somebody speaks (#93). White: these words stay. Grey: they can still change. A sentence that was not understood leaves a yellow line with its reason |
| [9-thinking-and-tools](9-thinking-and-tools.jpg) | while thClaws works (#93): the newest of what it thinks, each tool with what came back, each request, and the answer growing from its first letter |
| [10-speaks](10-speaks.jpg) | while the answer is spoken (#92), also when no loudspeaker is there: the spoken part bright, the sound as bars, how far it is, which voice and where it goes |

Pictures 8 to 10 are a proposal by hatcher for wishes that Nat has told in words, 29 December 2026. Nat has not said yes to them yet: what is built already and looks good may stay.

## The button of the HAT

- **Short press:** mutes, or listens again. It counts when the button comes up before 1 s.
- **Held for 1 s:** the other page, at once when the second is over. It changes nothing about muting.
- Muted has to be seen on both pages: the orb gets grey, the words change. On the terminal page the small orb and the two lines below it say so.

## Terminal page

- Tabs 50 px `#161618`, the chosen one `#0D0D0E` with 3 px of `#2FB37A`; left side 248 px `#121214`; lines `#2C2C30`; ground `#0D0D0E`.
- Banner: [banner.txt](banner.txt), from thClaws (MIT or Apache-2.0: add it to the licences), `#14A3A3`, characters of equal width, 20 px a line. At another size of monitor it has to stay whole, or be left out.
- `>` and the question 28 px, white. `[tool: NAME] ✓` grey `#A9A9AE`, the tick `#4CC26B`. Answer 28 px `#EDEDEF`. `❯` green with a cursor: ready for the next one.
- While it thinks: "กำลังคิด" and the seconds, in the place of the answer. An order that waits, was not taken or got lost says so here, too, as now.
- The small orb is the living one, 196 px, and moves with the voice.

## Page Flow

- The orb as in Flow OS, large, in the middle. Below it, centred: question 30 px `#9FD8F5`, answer 50 px `#FFF3D6`, up to three lines, longer ones smaller. The ground gets darker below, so that all can be read.
- No technical lines at the top and bottom.

## What stays as it is

Listening all the time, the waiting line, no order twice, five minutes until old orders go from the monitor, and all tests for it. A test sentence about something else than the moon.
Tool lines need the bridge to pass on what the command does. The stand-in should play them; from the real thClaws they are to come by `--output-format stream-json`, which nobody has tried here yet.
