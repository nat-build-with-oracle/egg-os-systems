#!/usr/bin/env python3
"""Stands in for thClaws: a question on standard input, an answer that shows what came. It asks nobody and does nothing.

  stand-in.py [SECONDS [WORDS]]      thinks for so long, and says so many words more
  stand-in.py --stream [SECONDS]     plays the events of an agent that uses two tools, for bridge.py --stream. It opens no file. The numbers of
                                     tokens are those of letters
  stand-in.py --thinks [SECONDS]     writes as thClaws 0.9.4 did with GLM on 29 December 2026: what it thinks, piece by piece in dim letters, and
                                     then an answer in Markdown. No events, also if it was asked for them
  stand-in.py --trace [SECONDS]      tells on its error output what claw-glm.py tells: three requests that nobody makes, two tools, what it thinks, and its answer
                                     as it grows
  stand-in.py --slow SECONDS [LAST] [breaks]      writes an answer of four sentences, each in so many seconds, the last one in LAST, and tells how far it is.
                                     breaks: it fails after two of them"""
import json, sys, time
if sys.argv[1:2] == ["--slow"]:
    sentences = "นี่คือคำตอบทดสอบที่ค่อย ๆ เขียนทีละประโยค และนี่คือประโยคที่สองของคำตอบเดียวกันซึ่งยาวกว่าประโยคแรกอีกพอสมควร แต่ประโยคที่สามมาช้ากว่านั้นเพราะต้องคิดอีกครั้งก่อนจะเขียนออกมาให้ครบ ดังนั้นประโยคที่สี่จึงเป็นประโยคสุดท้าย".split(" ")
    sentences = [" ".join(sentences[:3]), *sentences[3:]]; pause, so_far = float(sys.argv[2]), ""; last = float(sys.argv[3]) if sys.argv[3:4] and sys.argv[3] != "breaks" else pause; sys.stdin.read()
    for n, sentence in enumerate(sentences):
        if n == 2 and sys.argv[-1] == "breaks": sys.exit(1)
        for k in range(1, 9):
            time.sleep((last if n == 3 else pause) / 8); print("claw-trace " + json.dumps(dict(kind="answer", id=1, text=(so_far + sentence[:len(sentence) * k // 8]).strip()), ensure_ascii=False), file=sys.stderr, flush=True)
        so_far += sentence + " "
    print(so_far.strip())
    sys.exit()
if sys.argv[1:2] == ["--trace"]:
    def tell(**event): print("claw-trace " + json.dumps(event, ensure_ascii=False), file=sys.stderr, flush=True)
    question, pause = sys.stdin.read().strip(), float((sys.argv[2:] or [4])[0]) / 12
    for n, (thought, tool, given, back) in enumerate((("The user asks which files there are. ฉันควรดูในโฟลเดอร์ก่อน", "Ls", {"path": "."}, "กาแฟ.md notes.md"),
                                                       ("There are two files. ไฟล์กาแฟน่าจะมีคำตอบ ขอเปิดอ่านดูก่อน", "Read", {"path": "กาแฟ.md"}, "15 g"), ("Now I know enough to answer. ตอบสั้น ๆ", "", {}, "")), 1):
        tell(kind="request", id=n, at=time.time(), method="POST", url="https://nowhere.example/v1/chat/completions", model="stand-in", out=5000 + 300 * n, messages=2 * n, tools=["Ls", "Read", "Grep"])
        for k in range(1, 4): time.sleep(pause); tell(kind="thinking", id=n, text=thought[:len(thought) * k // 3], letters=len(thought) * k // 3)
        if tool: tell(kind="tool", id=f"{n}.1", at=time.time(), name=tool, request=n, **{"with": json.dumps(given, ensure_ascii=False)})
        tell(kind="request", id=n, status=200, ms=round(pause * 3000), first=round(pause * 1000), tokens_in=1000 * n, tokens_out=40, tokens_thinking=30, finish="tool_calls" if tool else "stop", **{"in": 2210})
        if tool: time.sleep(pause); tell(kind="tool", id=f"{n}.1", status="ok", ms=round(pause * 1000), back=back, **{"in": len(back.encode())})
    answer = "นี่คือคำตอบทดสอบ กาแฟหนึ่งแก้วใช้ผงกาแฟ 15 กรัม"
    for k in range(1, 9): time.sleep(pause / 2); tell(kind="answer", id=3, text=answer[:len(answer) * k // 8], letters=len(answer) * k // 8)
    print(answer)
    sys.exit()
if sys.argv[1:2] == ["--thinks"]:
    sys.stdin.read()
    for piece in "THOUGHT The", " user", " asks", " for\n", "the files. ", "ฉันควรดู", "โฟลเดอร์ก่อน", ".\n\n":
        print(f"\x1b[2;3m{piece}\x1b[0m", end="", flush=True); time.sleep(float((sys.argv[2:] or [2])[0]) / 8)
    print("\n**นี่คือคำตอบทดสอบ** มี 2 ไฟล์\n\n- `กาแฟ.md` สูตรกาแฟดริป\n- `notes.md` โน้ตประชุม")
    sys.exit()
if sys.argv[1:2] == ["--stream"]:
    def tell(**event): print(json.dumps(event, ensure_ascii=False), flush=True)
    def says(who, **part): tell(type=who, message={"role": who, "content": [part]})
    question, pause = sys.stdin.read().strip(), float((sys.argv[2:] or [2])[0]) / 4
    answer = "นี่คือคำตอบทดสอบ มี 3 ไฟล์\n- กาแฟ.md สูตรกาแฟดริป\n- shopping.md รายการซื้อของ\n- notes.md โน้ตประชุม"
    tell(type="system", subtype="init", model="stand-in/none", tools=["Ls", "Read", "Grep"])
    for id_, name, given in ("a", "Ls", {}), ("b", "Read", {"file_path": "/work/กาแฟ.md"}):
        time.sleep(pause); says("assistant", type="tool_use", id=id_, name=name, input=given)
        time.sleep(pause); says("user", type="tool_result", tool_use_id=id_, content="...")
    says("assistant", type="text", text=answer)
    tell(type="result", is_error=False, result=answer, usage={"input_tokens": len(question), "output_tokens": len(answer)})
    sys.exit()
question = sys.stdin.read().strip()
time.sleep(float(sys.argv[1]) if len(sys.argv) > 1 else 0)
print(f"ได้ยินแล้ว {len(question)} ตัวอักษร นี่คือคำตอบทดสอบ" + " น้ำแข็งก้อนนี้เย็นมาก" * int(sys.argv[2] if len(sys.argv) > 2 else 0))
