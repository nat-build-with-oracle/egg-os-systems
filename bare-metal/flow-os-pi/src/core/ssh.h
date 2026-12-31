// The server's half of ssh: bytes from the network go in, bytes for the network come out, and between them are a login, a command or a shell.
// There is no network in here, no clock, no waiting, and nothing gets allocated: a connection is one struct ssh of a fixed size, and the caller
// moves the bytes. Until somebody is INSIDE, they come from a stranger. Whatever they are, the worst that happens is OVER.
//
// How to use it: ssh_start(), then again and again whatever is possible of ssh_take(), ssh_work(), ssh_give(), until the state is OVER. As soon
// as "wants" says so, ssh_typed() and ssh_print() talk with the person at the other end, and ssh_finish() says goodbye.
#ifndef SSH_H
#define SSH_H

#include "core.h"
#ifdef __cplusplus
extern "C" {
#endif

struct ssh_host { uint8_t secret[64], open[32]; };             // the key with which this Pi proves that it is itself: its secret and its open half
void ssh_host_make(struct ssh_host *h, uint8_t seed[32]);      // from 32 random bytes, always the same one. Wipes the seed
enum { SSH_FINGERPRINT = 51 };
void ssh_fingerprint(char to[SSH_FINGERPRINT], const uint8_t open[32]);        // as the client shows it: SHA256:...
void ssh_sha256(uint8_t to[32], const void *from, size_t n);
// Random numbers for all of this. raw comes from hardware that makes them out of noise; false: it gives the same one again and again, so it is broken
bool ssh_random_start(const uint32_t raw[16]);
void ssh_random(void *to, size_t n);

// PACKET: the longest one that a server has to take, RFC 4253 section 6.1. FRONT: free bytes before it, for a login. TYPED: so much may lie here unread
enum { SSH_PACKET = 35000, SSH_FRONT = 32, SSH_OUT = 8192, SSH_TYPED = 4096, SSH_LISTS = 400, SSH_ANSWER = 1088 + 32 };

struct ssh {
    enum { SSH_OUTSIDE, SSH_INSIDE, SSH_OVER } state;          // INSIDE: logged in. OVER: send what ssh_give() still has, wait a moment until the client hangs up, then do so
    const char *why;                                           // it is OVER, in words. NULL: because it was finished
    int key;                                                   // with which of the keys it has come in, also when it is OVER. -1: it has not
    enum { SSH_NOTHING, SSH_SHELL, SSH_COMMAND } wants;
    bool terminal;                                             // somebody sits at one: with a prompt, an echo, and lines that end with \r\n
    char command[200];
    const char *takes;                                         // set it after ssh_start(): a command that begins like this gets its input, byte by byte, with ssh_typed().
                                                               // For all others nobody reads what is sent along. NULL: there is no such command
    unsigned packets;                                          // good ones that have come: if it grows, the other side is alive

    // nobody but ssh.c looks at the rest
    const struct ssh_host *host;
    const struct ssh_key *keys;
    int count, tries, step, status;
    void (*random)(void *to, size_t n);
    enum { KEX_NONE, KEX_LISTS, KEX_HALF, KEX_WORK, KEX_NEWKEYS } kex;             // what the key exchange waits for. NONE: there is none
    bool greeted, first, strict, hybrid, skip, login, asked;
    char version[256];                                         // the first line of the client
    uint8_t lists[SSH_LISTS];                                  // our half of the first message of a key exchange
    size_t version_n, lists_n, in_n, out_n, begin, length, shared_n;
    const uint8_t *half;                                       // what the client has sent for the new secret. Lies in "in"
    uint64_t hash[14];                                         // a SHA-256 that is not finished
    uint8_t once[32], secret[32], answer[SSH_ANSWER], shared[37], session[32];
    struct ssh_lock { bool on; uint32_t number; uint8_t key[64]; } lock_in, lock_out;
    uint8_t next_in[64];
    enum { CHANNEL_NONE, CHANNEL_OPEN, CHANNEL_CLOSED } channel;                   // CLOSED: by us
    bool ended, finish, ask, input;
    uint32_t theirs, most, window_out, window_in, eaten;
    size_t typed_n;
    char typed[SSH_TYPED];
    uint8_t out[SSH_OUT], in[SSH_FRONT + SSH_PACKET];
};

// keys: these may come in. They, the host and the function for random numbers stay where they are until the end
void ssh_start(struct ssh *s, const struct ssh_host *host, const struct ssh_key *keys, int count, void (*random)(void *to, size_t n));
// Bytes that came. Returns how many it has taken, at most one packet. 0: first ssh_work(), or ssh_give()
size_t ssh_take(struct ssh *s, const void *from, size_t n);
bool ssh_work(struct ssh *s);                                  // one step of a key exchange, each about a millisecond on a Pi. false: there is none to do
size_t ssh_give(const struct ssh *s, const uint8_t **from);    // how many bytes there are to send, and where
void ssh_given(struct ssh *s, size_t n);                       // so many of them are sent

int ssh_typed(struct ssh *s, char *to, int max);               // what was typed. 0: nothing now, -1: nothing will come any more
size_t ssh_print(struct ssh *s, const char *text, size_t n);   // returns how much of it was taken: the other side may have no room
void ssh_finish(struct ssh *s, int status);                    // that was all: status is 0 if it went well. The other side then hangs up
void ssh_ask(struct ssh *s);                                   // "are you still there?" Any answer counts in "packets"
void ssh_hang_up(struct ssh *s, const char *why);
void ssh_gone(struct ssh *s);                                  // the network says that nobody is there any more
void ssh_wipe(struct ssh *s);                                  // at the very end: nothing of its keys stays in the memory

#ifdef __cplusplus
}
#endif
#endif
