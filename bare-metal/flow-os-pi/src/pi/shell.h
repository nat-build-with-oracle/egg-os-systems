// The shell, for its three places: at the serial port and on the screen (shell.cpp), and from another computer (remote.cpp).
#pragma once
#include "pi.h"
#include <circle/sched/task.h>

class Shell : public CTask
{
public:
    Shell(const char *name) : CTask(0x8000) { SetName(name); }
    void Run(void) override;
    void print(const char *fmt, ...) __attribute__((format(printf, 2, 3)));
    virtual bool gone(void) { return false; }                  // nobody is there any more who would read an answer: a long command can stop
    // A long command asks this now and then: nobody is there any more, or somebody has typed Ctrl-C. What else gets typed waits until it has ended
    bool stopped(void)
    {
        char c;
        while (!halted && !quiet && early_n < (int)sizeof early && read(&c, 1) > 0) {
            if (c == 3) halted = true, early_n = 0;
            else early[early_n++] = c;
        }
        return halted || gone();
    }
    virtual bool leave(void) { return false; }                 // "exit". false: behind this shell there is nothing to go back to
    virtual void goodbye(void) { }                             // the Pi starts again in a moment
    virtual bool updates(void) { return false; }               // whoever is there may bring a new system
    virtual int input(char *, int) { return -1; }              // what came along with a command, as it was sent. 0: nothing now, -1: nothing will come any more
    void fail(void) { failed = 1; }                            // what the command wanted did not happen

protected:
    virtual void write(int kind, const char *s, size_t n) = 0; // kind 0: the log, 1: an answer
    virtual int read(char *to, int max) = 0;                   // what was typed, without waiting
    virtual enum edit edit(char c) = 0;                        // one of these keys
    virtual void hide(void) { }                                // the line that is being typed, because something else gets written there
    virtual void show(void) { }                                // and again, after that
    int run(void);                                             // the line. Returns 0, 1 if it failed, or 127 if there is no such command
    char line[sizeof typed.line];                              // the one that is complete now
    unsigned told = 0;                                         // lines of the log
    bool quiet = false;                                        // a program is at the other end: it wants the answers and nothing else
    bool over = false;
    int status = 0;                                            // of the last command
    bool halted = false;                                       // Ctrl-C while a command runs

private:
    bool tell_log(void);
    int failed = 0;
    char early[64];                                            // typed while a command runs
    int early_n = 0;
    char out[4200];
};

// bench.cpp
void bench(Shell *s, char **words);
void pmu(Shell *s, char **words);

// Somebody's terminal is at the other end, and everything goes there as a stream of bytes
class Terminal : public Shell
{
public:
    Terminal(const char *name) : Shell(name) { }

protected:
    virtual void send(const char *s, size_t n) = 0;            // comes back when all of it is on its way
    void write(int kind, const char *s, size_t n) override;
    enum edit edit(char c) override;
    void hide(void) override;
    void show(void) override;
    struct editor keys = { };

private:
    char whole[220];
};

// ---- gpu.cpp: what the graphics hardware of a real Pi can do for us

void gpu_layer(Shell *s, char **words);
void gpu_probe(Shell *s, char **words);

// speaker.cpp
void speaker_tone(Shell *s, char **words);

// update.cpp
void update_try(Shell *s, char **words);
void update_keep(Shell *s, char **words);
void update_back(Shell *s, char **words);
