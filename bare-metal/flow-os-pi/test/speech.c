// The request with a phrase in it, and everything that a server may answer. Each answer comes at once, byte by byte and in random
// pieces: the result must be the same. Whatever is read or written lies in a block that is exactly as large as speech.c was told, so
// that the sanitizer sees one byte too far. "speech DIRECTORY" writes the answers as seeds for fuzz-speech.c.
#include "../src/core/speech.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failed;

static void check(bool right, const char *what)
{
    printf("%s %s\n", right ? "ok" : "FAILED", what);
    failed |= !right;
}

// ---- answers

#define OK "HTTP/1.1 200 OK\r\n"
#define JSON OK "Content-Type: application/json\r\n\r\n"      // until the end
#define TEXT(s) JSON "{\"text\":\"" s "\"}"
#define EARLY "the answer ends too early"
#define NO_JSON "the answer is no JSON"
#define NO_HTTP "the answer is no HTTP"
#define LENGTH "the answer has a wrong length"
#define PACKED "the answer is packed"
#define NO_TEXT "the answer has no text"
#define KO "\xe0\xb8\x81"                                      // a Thai letter, a vowel above it, a tone mark
#define II "\xe0\xb8\xb5"
#define EK "\xe0\xb9\x88"
#define NONE "\xef\xbf\xbd"                                    // U+FFFD: a character that was none

#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
// n: if there is a 0 in it
static const struct { const char *what, *answer, *text, *wrong; int status; size_t n, room; } cases[] = {
    // servers as they should be
    { "with a length", OK "Content-Length: 16\r\n\r\n{\"text\":\"hello\"}", "hello", NULL, 200 },
    { "until the end, HTTP/1.0", "HTTP/1.0 200 OK\r\nServer: x\r\n\r\n{\"text\": \"hello\"}", "hello", NULL, 200 },
    { "in chunks", OK "Transfer-Encoding: chunked\r\n\r\n5\r\n{\"tex\r\n00c;x=\"y\"\r\nt\": \"hello\"}\r\n0\r\n\r\n", "hello", NULL, 200 },
    { "in chunks of one byte", OK "transfer-encoding:chunked\r\n\r\n1\r\n{\r\n1\r\n\"\r\n4\r\ntext\r\n1\r\n\"\r\n1\r\n:\r\n1\r\n\"\r\n1\r"
        "\na\r\n1\r\n\"\r\n1\r\n}\r\n0\r\n\r\n",
      "a", NULL, 200 },
    { "OpenAI's own, with more in it",
        OK "Content-Length: 117\r\n\r\n{\"text\":\"Imagine.\",\"usage\":{\"type\":\"tokens\",\"input_tokens\":14,\"input_token_details\":"
      "{\"text_tokens\":0},\"total\":[1,2]}}", "Imagine.", NULL, 200 },
    { "verbose: the text of its parts is not the text",
        JSON "{\"segments\":[{\"id\":0,\"text\":\"a part\",\"x\":{\"text\":\"b\"}}],\"language\":\"thai\",\"text\":\"all of it\"}",
      "all of it", NULL, 200 },
    { "whisper.cpp: a blank before, a new line behind", TEXT(" one two\\n"), "one two", NULL, 200 },
    { "after \"wait\"", "HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 103 Early Hints\r\nContent-Length: 7\r\n\r\n" OK "Content-Length: 12\r\n\r"
        "\n{\"text\":\"a\"}", "a", NULL, 200 },
    { "lines that end without \\r", "HTTP/1.1 200 OK\nContent-Length: 12\n\n{\"text\":\"a\"}", "a", NULL, 200 },
    { "no word behind the number", "HTTP/1.1 200\r\n\r\n{\"text\":\"a\"}", "a", NULL, 200 },
    { "another good number", "HTTP/1.1 201 Created\r\n\r\n{\"text\":\"a\"}", "a", NULL, 201 },
    { "nothing was said", TEXT(""), "", NULL, 200 },
    { "only blanks were said", TEXT(" \\n \\u0000 "), "", NULL, 200 },
    { "blanks everywhere", JSON "\r\n\t { \"a\" : [ ] , \"b\" : { } , \"text\" \t: \"a  b\" , \"c\" : [ 1 , -2.5e+3 , true , null ] } ",
        "a b", NULL, 200 },
    { "Thai", TEXT(KO II EK " \\u0e01\\u0e35\\u0E48"), KO II EK " " KO II EK, NULL, 200 },
    { "a character of 4 bytes, and as a pair", TEXT("\xf0\x9f\x98\x80\\ud83d\\uDE00"), "\xf0\x9f\x98\x80\xf0\x9f\x98\x80", NULL, 200 },
    { "each way to hide a character", TEXT("\\\"\\\\\\/\\b\\f\\n\\r\\t\\u0041\\u00e9."), "\"\\/ A\xc3\xa9.", NULL, 200 },
    { "the name hidden", JSON "{\"\\u0074e\\u0078t\":\"a\"}", "a", NULL, 200 },
    { "twice: the last one counts", JSON "{\"text\":\"first\",\"text\":\"a\"}", "a", NULL, 200 },
    { "an error that is none", JSON "{\"text\":\"a\",\"error\":\"b\"}", "a", NULL, 200 },
    { "an error before the text", JSON "{\"error\":\"b\",\"text\":\"a\"}", "a", NULL, 200 },
    { "a length and chunks: the chunks count",
        OK "Content-Length: 3\r\nTransfer-Encoding: chunked\r\n\r\nc\r\n{\"text\":\"a\"}\r\n0\r\n\r\n", "a", NULL, 200 },
    { "the same length twice", OK "Content-Length: 12\r\ncontent-length:  0012  \r\n\r\n{\"text\":\"a\"}", "a", NULL, 200 },
    { "more behind the end", OK "Content-Length: 12\r\n\r\n{\"text\":\"a\"}HTTP/1.1 500 no", "a", NULL, 200 },
    { "a header line without an end to it",
        OK "X: 0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789\r\nContent-Length: "
            "12\r\n\r\n{\"text\":\"a\"}",
      "a", NULL, 200 },
    { "chunks with small and capital letters in their lengths",
        OK "Transfer-Encoding: chunked\r\n\r\nF\r\n{\"text\":\"0123\"}\r\n0\r\n\r\n", "0123", NULL, 200 },
    { "a chunk with a longer length", OK "Transfer-Encoding: chunked\r\n\r\n1a\r\n{\"text\":\"0123456789abcde\"}\r\n0\r\n\r\n",
        "0123456789abcde", NULL, 200 },
    { "a chunk with a longer length, capitals", OK "Transfer-Encoding: chunked\r\n\r\n1A\r\n{\"text\":\"0123456789abcde\"}\r\n0\r\n\r\n",
        "0123456789abcde", NULL, 200 },
    { "a value that nobody needs, misspelt", JSON "{\"a\":t0azAZ9.-+,\"text\":\"a\"}", "a", NULL, 200 },
    { "names of headers in capitals", OK "TRANSFER-ENCODING: CHUNKED\r\n\r\nc\r\n{\"text\":\"a\"}\r\n0\r\n\r\n", "a", NULL, 200 },
    { "the longest length that is believed", OK "Content-Length: 1048576\r\n\r\n{\"text\":\"a\"}", "a", NULL, 200 },
    { "HTTP/1.9", "HTTP/1.9 200 OK\r\n\r\n{\"text\":\"a\"}", "a", NULL, 200 },
    { "the last number that says \"wait\"", "HTTP/1.1 199 X\r\n\r\n" TEXT("a"), "a", NULL, 200 },
    { "values that begin with the first and the last digit", JSON "{\"a\":0,\"b\":9,\"c\":-9,\"text\":\"a\"}", "a", NULL, 200 },
    { "the last number that is good", "HTTP/1.1 299 X\r\n\r\n{\"text\":\"a\"}", "a", NULL, 299 },
    { "names that only begin like \"text\"",
        JSON "{\"text2\":\"b\",\"tex\":\"c\",\"\":\"d\",\"texttexttext\":\"e\",\"Text\":\"f\",\"text\":\"a\",\"text\\u0000\":\"g\",\"\\"
            "u0174ext\":\"h\"}",
      "a", NULL, 200 },

    // servers that refuse, and say why
    { "refused, and why, as OpenAI says it",
        "HTTP/1.1 404 Not Found\r\nContent-Length: 65\r\n\r\n{\"error\":{\"message\":\"no model of this name\",\"type\":\"x\",\"code\":n"
        "ull}}",
      "no model of this name", "the server refuses", 404 },
    { "refused, and why, in one word", "HTTP/1.1 401 Unauthorized\r\n\r\n{\"error\": \"wrong key\"}", "wrong key", "the server refuses",
        401 },
    { "refused, and why, as FastAPI says it", "HTTP/1.1 422 X\r\n\r\n{\"detail\":\"Field required\"}", "Field required",
        "the server refuses", 422 },
    { "refused with a list of reasons, as FastAPI does it",
        "HTTP/1.1 422 X\r\n\r\n{\"detail\":[{\"type\":\"missing\",\"loc\":[\"body\",\"file\"],\"msg\":\"Field required\",\"input\":null}]}",
      "Field required", "the server refuses", 422 },
    { "refused with a list of words", "HTTP/1.1 422 X\r\n\r\n{\"error\":[\"a\",\"b\"]}", "", "the server refuses", 422 },
    { "refused, and why, but too deep", "HTTP/1.1 422 X\r\n\r\n{\"error\":{\"x\":{\"y\":{\"message\":\"a\"}}}}", "", "the server refuses",
        422 },
    { "refused with a page for people", "HTTP/1.1 502 Bad Gateway\r\nContent-Length: 6\r\n\r\n<html>", "", "the server refuses", 502 },
    { "refused without a word", "HTTP/1.1 503 Busy\r\nContent-Length: 0\r\n\r\n", "", "the server refuses", 503 },
    { "the first number that is not good", "HTTP/1.1 300 X\r\n\r\n{\"text\":\"a\"}", "", "the server refuses", 300 },
    { "the last number there is", "HTTP/1.1 999 X\r\n\r\n{\"error\":\"a\"}", "a", "the server refuses", 999 },
    { "a number behind the last one", "HTTP/1.1 1000 X\r\n\r\n{\"error\":\"a\"}", "", "the answer is no HTTP", 0 },
    { "somewhere else", "HTTP/1.1 301 Moved\r\nLocation: http://192.0.2.1/\r\n\r\n", "", "the server refuses", 301 },
    { "refused, with a text: that is no reason", "HTTP/1.1 500 X\r\n\r\n{\"text\":\"half\"}", "", "the server refuses", 500 },
    { "good, but with an error instead of a text", JSON "{\"text\":null,\"error\":\"no 'file' field in the request\"}",
        "no 'file' field in the request", NO_TEXT, 200 },
    { "refused, in the middle of a word", "HTTP/1.1 400 X\r\n\r\n{\"error\":\"wro", "wro", "the server refuses", 400 },

    // no text in it
    { "nothing at all", "", "", "no answer", 0 },
    { "an empty answer", OK "Content-Length: 0\r\n\r\n", "", "the answer is empty", 200 },
    { "no answer, but good", "HTTP/1.1 204 No Content\r\n\r\n", "", EARLY, 204 },
    { "an empty object", JSON "{}", "", NO_TEXT, 200 },
    { "an empty object with the last number that is good", "HTTP/1.1 299 X\r\n\r\n{}", "", NO_TEXT, 299 },
    { "another text", JSON "{\"a\":{\"text\":\"b\"}}", "", NO_TEXT, 200 },
    { "a text that is a number", JSON "{\"text\":5}", "", NO_TEXT, 200 },
    { "a text that is a list", JSON "{\"text\":[\"a\"]}", "", NO_TEXT, 200 },
    { "a text that is an object", JSON "{\"text\":{\"text\":\"a\"}}", "", NO_TEXT, 200 },
    { "a text, and then none", JSON "{\"text\":\"a\",\"text\":false}", "", NO_TEXT, 200 },

    // no JSON
    { "a text without JSON", JSON "hello", "", NO_JSON, 200 },
    { "a list", JSON "[{\"text\":\"a\"}]", "", NO_JSON, 200 },
    { "only a string", JSON "\"text\"", "", NO_JSON, 200 },
    { "a name without quotes", JSON "{text:\"a\"}", "", NO_JSON, 200 },
    { "single quotes, as Python prints it", JSON "{'text':'a'}", "", NO_JSON, 200 },
    { "no colon", JSON "{\"text\" \"a\"}", "", NO_JSON, 200 },
    { "something else instead of a colon", JSON "{\"text\"=\"a\"}", "", NO_JSON, 200 },
    { "something else instead of a comma", JSON "{\"a\":1;\"text\":\"a\"}", "", NO_JSON, 200 },
    { "a value is missing", JSON "{\"a\":,\"text\":\"a\"}", "", NO_JSON, 200 },
    { "the last value is missing", JSON "{\"text\":\"a\",\"a\":}", "", NO_JSON, 200 },
    { "a word that is none", JSON "{\"a\":x,\"text\":\"a\"}", "", NO_JSON, 200 },
    { "two colons", JSON "{\"text\"::\"a\"}", "", NO_JSON, 200 },
    { "a comma at the end", JSON "{\"text\":\"a\",}", "", NO_JSON, 200 },
    { "a comma at the start", JSON "{,\"text\":\"a\"}", "", NO_JSON, 200 },
    { "no comma", JSON "{\"a\":1 \"text\":\"a\"}", "", NO_JSON, 200 },
    { "a list that ends as an object", JSON "{\"a\":[1},\"text\":\"a\"}", "", NO_JSON, 200 },
    { "an object that ends as a list", JSON "{\"text\":\"a\"]", "", NO_JSON, 200 },
    { "a comma at the end of a list", JSON "{\"a\":[1,],\"text\":\"a\"}", "", NO_JSON, 200 },
    { "a new line in a string", TEXT("a\nb"), "", NO_JSON, 200 },
    { "a 0 in a string", JSON "{\"text\":\"a\0b\"}", "", NO_JSON, 200, sizeof JSON "{\"text\":\"a\0b\"}" - 1 },
    { "an escape that is none", TEXT("a\\x41"), "", NO_JSON, 200 },
    { "an escape with a 0", JSON "{\"text\":\"a\\\0\"}", "", NO_JSON, 200, sizeof JSON "{\"text\":\"a\\\0\"}" - 1 },
    { "an escape with a sign", TEXT("\\u+041"), "", NO_JSON, 200 },
    { "escapes with the neighbours of the digits", TEXT("\\u004/"), "", NO_JSON, 200 },
    { "escapes with the neighbours of the digits, behind 9", TEXT("\\u004:"), "", NO_JSON, 200 },
    { "escapes with the neighbours of the digits, before a", TEXT("\\u004`"), "", NO_JSON, 200 },
    { "escapes with the neighbours of the digits, behind f", TEXT("\\u004g"), "", NO_JSON, 200 },
    { "an escape with too few digits", TEXT("\\u41"), "", NO_JSON, 200 },
    { "packed with gzip", OK "Content-Encoding: gzip\r\n\r\n\x1f\x8b\b\0\0", "", NO_JSON, 200,
        sizeof OK "Content-Encoding: gzip\r\n\r\n\x1f\x8b\b\0\0" - 1 },
    { "a mark at the start that some editors make", JSON "\xef\xbb\xbf{\"text\":\"a\"}", "", NO_JSON, 200 },

    // characters that are none, and some that are not welcome
    { "half a pair", TEXT("a\\ud83d"), "a" NONE, NULL, 200 },
    { "half a pair, then a letter", TEXT("a\\ud83db\\ud83d\\n."), "a" NONE "b" NONE " .", NULL, 200 },
    { "the wrong half of a pair", TEXT("a\\ude00b"), "a" NONE "b", NULL, 200 },
    { "a pair the wrong way around", TEXT("\\ude00\\ud83d"), NONE NONE, NULL, 200 },
    { "two first halves, then the second", TEXT("\\ud83d\\ud83d\\ude00"), NONE "\xf0\x9f\x98\x80", NULL, 200 },
    { "bytes that are no character", TEXT("a\xff\xc0\x80 \x80z"), "a" NONE NONE NONE " " NONE "z", NULL, 200 },
    { "a character that is cut", TEXT("a\xe0\xb8"), "a" NONE, NULL, 200 },
    { "a character that is cut, and another one", TEXT("\xe0\xb8" KO "\xf0\x9f\x98q"), NONE KO NONE "q", NULL, 200 },
    { "a character that is longer than it has to be", TEXT("\xe0\x80\x80\xf0\x80\x80\x80."), NONE NONE NONE NONE NONE NONE NONE ".", NULL,
        200 },
    { "halves of a pair as bytes, and beyond the last one", TEXT("\xed\xa0\x80\xf4\x90\x80\x80."), NONE NONE NONE NONE NONE NONE NONE ".",
        NULL, 200 },
    { "commands for a terminal", TEXT("a\\u001b[2J\\u007f\\u009b\xc2\x9b" "b\\u0007"), "a [2J b", NULL, 200 },
    { "what turns the line around, and what nobody sees", TEXT("a\\u202eb\\u2066c\\u200bd\\ufeff\\u2028e\\udb40\\udc41\\uffff\\ufdd0"),
        "abcd e", NULL, 200 },

    { "all digits, small and capital", TEXT("\\u0123\\u4567\\u89ab\\ucdef\\u89AB\\uCDEF"),
        "\xc4\xa3\xe4\x95\xa7\xe8\xa6\xab\xec\xb7\xaf\xe8\xa6\xab\xec\xb7\xaf", NULL, 200 },
    { "the last character of 2 bytes and the first of 3", TEXT("\\u07ff\\u0800"), "\xdf\xbf\xe0\xa0\x80", NULL, 200 },
    { "the last character of all, as bytes", TEXT("\xf4\x8f\xbf\xbd"), "\xf4\x8f\xbf\xbd", NULL, 200 },
    { "second halves only", TEXT("\\udc00\\udc00."), NONE NONE ".", NULL, 200 },
    { "half a pair, then what comes after the pairs", TEXT("\\ud83d\\ue000"), NONE "\xee\x80\x80", NULL, 200 },
    { "the first and the last pair", TEXT("\\ud800\\udc00\\udbff\\udffd"), "\xf0\x90\x80\x80\xf4\x8f\xbf\xbd", NULL, 200 },
    { "the last second half, and the neighbours of the pairs", TEXT("\\udfff\\ud7ff\\ue000"), NONE "\xed\x9f\xbf\xee\x80\x80", NULL, 200 },
    { "neighbours of what nobody sees",
        TEXT("\\u200a\\u200b\\u200f\\u2010|\\u202a\\u202e\\u202f|\\u205f\\u2060\\u206f\\u2070|\\ufdcf\\ufdd0\\ufdef\\ufdf0"),
      "\xe2\x80\x90| | \xe2\x81\xb0|\xef\xb7\x8f\xef\xb7\xb0", NULL, 200 },
    { "blanks of any width", TEXT("\\u3000a\\u3000\\u2003b\\u1680c\\u2000\\u200ad\\u202fe\\u205f"), "a b c d e", NULL, 200 },
    { "only a wide blank was said", TEXT("\\u3000"), "", NULL, 200 },
    { "neighbours of the wide blanks", TEXT("\\u167f\\u1681\\u1fff\\u2030\\u205e\\u2fff\\u3001"),
        "\xe1\x99\xbf\xe1\x9a\x81\xe1\xbf\xbf\xe2\x80\xb0\xe2\x81\x9e\xe2\xbf\xbf\xe3\x80\x81", NULL, 200 },
    { "more that nobody sees, or that turns the line around, and its neighbours",
        TEXT("a\\u00adb\\u061cc\\u180ed\\ufff9e\\ufffaf\\ufffb|\\u00ac\\u00ae\\u061b\\u061d\\u180d\\u180f\\ufff8\\ufffc"),
      "abcdef|\xc2\xac\xc2\xae\xd8\x9b\xd8\x9d\xe1\xa0\x8d\xe1\xa0\x8f\xef\xbf\xb8\xef\xbf\xbc", NULL, 200 },
    { "neighbours of the characters that tag others", TEXT("\\udb3f\\udffd\\udb40\\udc00\\udb43\\udfff\\udb44\\udc00"),
        "\xf3\x9f\xbf\xbd\xf3\xa1\x80\x80", NULL, 200 },
    { "neighbours of the commands", TEXT("!~\\u007f\\u00a0\\u00a1\\u0080.\\u009f."), "!~ \xc2\xa1 . .", NULL, 200 },
    { "lines and paragraphs", TEXT("a\\u2028b\\u2029c\\u2027\\u2030"), "a b c\xe2\x80\xa7\xe2\x80\xb0", NULL, 200 },

    // room
    { "just enough room", TEXT("abcde"), "abcde", NULL, 200, 0, 6 },
    { "too little room", TEXT("abcdef"), "abcde", NULL, 200, 0, 6 },
    { "too little room for a blank and a letter", TEXT("abcd efg"), "abcd", NULL, 200, 0, 6 },
    { "too little room for a blank and a letter: nothing smaller comes behind it", TEXT("abcd " KO "e"), "abcd", NULL, 200, 0, 7 },
    { "too little room for half of a character", TEXT("a" KO KO), "a" KO, NULL, 200, 0, 7 },
    { "too little room for the mark on a letter", TEXT("a " KO II EK), "a", NULL, 200, 0, 10 },
    { "just enough room for the mark on a letter", TEXT("a " KO II EK), "a " KO II EK, NULL, 200, 0, 12 },
    { "marks without a letter", TEXT(II EK), "", NULL, 200, 0, 6 },
    { "too little room for a mark behind a plain letter", TEXT("ab\\u0301"), "a", NULL, 200, 0, 4 },
    { "room for nothing but the end", TEXT("abc"), "", NULL, 200, 0, 1 },
    { "the error does not fit", "HTTP/1.1 400 X\r\n\r\n{\"error\":\"wrong key\"}", "wro", "the server refuses", 400, 0, 4 },

    // it ends too early
    { "it ends in the first line", "HTTP/1.1 20", "", EARLY, 0 },
    { "it ends in the headers", OK "Content-Le", "", EARLY, 200 },
    { "it ends before the text", JSON, "", EARLY, 200 },
    { "it ends in the text", JSON "{\"text\":\"hel", "", EARLY, 200 },
    { "it ends before the last bracket", JSON "{\"text\":\"hello\"", "", EARLY, 200 },
    { "it is shorter than it says", OK "Content-Length: 99\r\n\r\n{\"text\":\"a\"", "", EARLY, 200 },
    { "it is longer than it says", OK "Content-Length: 11\r\n\r\n{\"text\":\"a\"}", "", EARLY, 200 },
    { "the last chunk comes too early", OK "Transfer-Encoding: chunked\r\n\r\n3\r\n{\"t\r\n0\r\n\r\n", "", EARLY, 200 },
    { "only \"wait\"", "HTTP/1.1 100 Continue\r\n\r\n", "", EARLY, 100 },

    // no HTTP
    { "another protocol", "SSH-2.0-OpenSSH_9.6\r\n", "", NO_HTTP, 0 },
    { "HTTP/2", "\0\0\x12\4\0\0\0\0\0\n", "", NO_HTTP, 0, 10 },
    { "HTTP/2 that looks like HTTP/1", "HTTP/2.0 200 OK\r\n", "", NO_HTTP, 0 },
    { "a version without a point", "HTTP/1x1 200 OK\r\n", "", NO_HTTP, 0 },
    { "a version that is no number", "HTTP/1.x 200 OK\r\n", "", NO_HTTP, 0 },
    { "a version before 0", "HTTP/1./ 200 OK\r\n", "", NO_HTTP, 0 },
    { "a version behind 9", "HTTP/1.: 200 OK\r\n", "", NO_HTTP, 0 },
    { "no blank behind the version", "HTTP/1.1-200 OK\r\n", "", NO_HTTP, 0 },
    { "the text without HTTP", "{\"text\":\"a\"}\n", "", NO_HTTP, 0 },
    { "a number that is too short", "HTTP/1.1 20 OK\r\n", "", NO_HTTP, 0 },
    { "a number that is too long", "HTTP/1.1 2000 OK\r\n", "", NO_HTTP, 0 },
    { "a number that is too small", "HTTP/1.1 099 OK\r\n", "", NO_HTTP, 0 },
    { "no number", "HTTP/1.1 OK\r\n", "", NO_HTTP, 0 },
    { "a number with something behind it", "HTTP/1.1 200OK\r\n", "", NO_HTTP, 0 },
    { "an empty line first", "\r\n" TEXT("a"), "", NO_HTTP, 0 },
    { "it wants to speak something else", "HTTP/1.1 101 Switching Protocols\r\n\r\n", "", NO_HTTP, 101 },

    // lengths that lie
    { "a length below 0", OK "Content-Length: -1\r\n\r\n{}", "", LENGTH, 200 },
    { "a length with a sign", OK "Content-Length: +12\r\n\r\n{}", "", LENGTH, 200 },
    { "a length of 16 digits base", OK "Content-Length: 0xc\r\n\r\n{}", "", LENGTH, 200 },
    { "no length", OK "Content-Length:\r\n\r\n{}", "", LENGTH, 200 },
    { "a length with a letter", OK "Content-Length: 1a\r\n\r\n{}", "", LENGTH, 200 },
    { "a length with what comes after 9", OK "Content-Length: 1:\r\n\r\n{}", "", LENGTH, 200 },
    { "a length with what comes before 0", OK "Content-Length: 1/\r\n\r\n{}", "", LENGTH, 200 },
    { "two lengths in a line", OK "Content-Length: 12, 12\r\n\r\n{}", "", LENGTH, 200 },
    { "two lengths", OK "Content-Length: 12\r\nContent-Length: 13\r\n\r\n{}", "", LENGTH, 200 },
    { "a length that wraps around", OK "Content-Length: 18446744073709551628\r\n\r\n{}", "", LENGTH, 200 },
    { "a chunk of 32 bytes, and four more",
        OK "Transfer-Encoding: chunked\r\n\r\n20\r\n{\"text\":\"abcdefghijklmnopqrstuvw\r\n4\r\nxy\"}\r\n0\r\n\r\n",
        "abcdefghijklmnopqrstuvwxy", NULL, 200 },
    { "a chunk as long as the letter after f", OK "Transfer-Encoding: chunked\r\n\r\ng\r\n{\"text\":\"a\"}    \r\n0\r\n\r\n", "", LENGTH,
        200 },
    { "a length that nobody believes", OK "Content-Length: 1048577\r\n\r\n{}", "", LENGTH, 200 },
    { "a length in a line that is too long",
        OK "Content-Length:                                                                     12\r\n\r\n{}", "", LENGTH, 200 },
    { "a chunk that wraps around", OK "Transfer-Encoding: chunked\r\n\r\n10000000000000001\r\n{", "", LENGTH, 200 },
    { "a chunk below 0", OK "Transfer-Encoding: chunked\r\n\r\n-1\r\n{", "", LENGTH, 200 },
    { "a chunk with a letter that is no digit", OK "Transfer-Encoding: chunked\r\n\r\n1g\r\n{", "", LENGTH, 200 },
    { "a chunk with what comes before a", OK "Transfer-Encoding: chunked\r\n\r\n1`\r\n{", "", LENGTH, 200 },
    { "a chunk without a length", OK "Transfer-Encoding: chunked\r\n\r\n\r\n{", "", LENGTH, 200 },
    { "a chunk that is longer than it says", OK "Transfer-Encoding: chunked\r\n\r\n3\r\n{\"te\r\n", "", LENGTH, 200 },
    { "packed in another way", OK "Transfer-Encoding: gzip, chunked\r\n\r\n1\r\n{", "", PACKED, 200 },
    { "packed twice", OK "Transfer-Encoding: chunked\r\nTransfer-Encoding: chunked\r\n\r\n1\r\n{", "", PACKED, 200 },
};
enum { CASES = sizeof cases / sizeof *cases };

struct result { enum speech_state state; int status; size_t n; const char *wrong; char text[300]; };

// pieces 0: at once; 1: byte by byte; else: random ones
static struct result answer(const char *bytes, size_t n, size_t room, int pieces)
{
    struct speech_answer a;
    struct result r = { 0 };
    char *to = malloc(room);
    memset(&a, 0xa5, sizeof a);
    speech_listen(&a, to, room);
    for (size_t at = 0; at < n && a.state == SPEECH_WAITS;) {
        size_t k = pieces == 0 ? n : pieces == 1 ? 1 : (size_t)rand() % 20;
        if (k > n - at) k = n - at;
        char *piece = malloc(k);
        memcpy(piece, bytes + at, k);
        speech_read(&a, piece, k);
        free(piece);
        at += k;
    }
    r.state = speech_end(&a);
    r.status = a.status, r.n = a.n, r.wrong = a.wrong;
    snprintf(r.text, sizeof r.text, "%s", room ? to : "");
    if (room && (strlen(to) != a.n || a.n >= room)) r.state = SPEECH_WAITS;            // it never is that here: the check below fails
    free(to);
    return r;
}

static void test_answers(void)
{
    for (int i = 0; i < CASES; i++) {
        const size_t n = cases[i].n ? cases[i].n : strlen(cases[i].answer), room = cases[i].room ? cases[i].room : 200;
        struct result first = answer(cases[i].answer, n, room, 0);
        bool right = first.state == (cases[i].wrong ? SPEECH_WRONG : SPEECH_TEXT) && first.status == cases[i].status
            && !strcmp(first.text, cases[i].text);
        if (cases[i].wrong) right &= first.wrong && !strcmp(first.wrong, cases[i].wrong);
        bool same = true;
        for (int k = 1; k < 60; k++) {
            struct result r = answer(cases[i].answer, n, room, k);
            same &= r.state == first.state && r.status == first.status && !strcmp(r.text, first.text) && r.wrong == first.wrong;
        }
        check(right && same, cases[i].what);
        if (!right) printf("  got %d, %d, \"%s\", %s\n", first.state, first.status, first.text, first.wrong ? first.wrong : "");
        if (!same) printf("  another result in other pieces\n");
    }
    struct result r = answer(cases[0].answer, strlen(cases[0].answer), 0, 0);
    check(r.state == SPEECH_TEXT && !r.n, "no room at all");
}

static int put(char *to, unsigned c)                           // UTF-8
{
    if (c < 0x80) return to[0] = (char)c, 1;
    if (c < 0x800) return to[0] = (char)(0xc0 | c >> 6), to[1] = (char)(0x80 | (c & 63)), 2;
    if (c < 0x10000) return to[0] = (char)(0xe0 | c >> 12), to[1] = (char)(0x80 | (c >> 6 & 63)), to[2] = (char)(0x80 | (c & 63)), 3;
    return to[0] = (char)(0xf0 | c >> 18), to[1] = (char)(0x80 | (c >> 12 & 63)), to[2] = (char)(0x80 | (c >> 6 & 63)),
        to[3] = (char)(0x80 | (c & 63)), 4;
}

// when there is no room for a mark, its letter goes as well. And nothing else
static void test_marks(void)
{
    int wrong = 0;
    // everything up to 0x1f00, then the start of each plane
    for (unsigned c = 0xa1; c < 0x101000; c += c >= 0x1f00 && (c & 0xfff) == 0xfff ? 0xf001 : 1) {
        if (c >= 0x1f00 && c < 0x10000) c = 0x10000;
        const bool mark = (c >= 0x300 && c < 0x370) || c == 0xe31 || (c >= 0xe33 && c <= 0xe3a) || (c >= 0xe47 && c <= 0xe4e);
        if (c >> 12 == 0xe0 || c == 0xad || c == 0x61c || c == 0x1680 || c == 0x180e) continue;        // nobody sees those
        char bytes[200], this[5] = "", want[20];
        const int size = put(this, c);
        // "a", a letter, this character: there is no room for the character
        int n = sprintf(bytes, TEXT("a" KO "%s"), this);
        struct result r = answer(bytes, (size_t)n, 5, 0);
        wrong += r.state != SPEECH_TEXT || strcmp(r.text, mark ? "a" : "a" KO);
        // "a", a letter, this character, a mark: there is no room for the mark. If this character is one as well, the letter loses two
        // and goes
        n = sprintf(bytes, TEXT("a" KO "%s" EK), this);
        r = answer(bytes, (size_t)n, 5 + (size_t)size, 0);
        snprintf(want, sizeof want, "%s", mark ? "a" : "a" KO);
        wrong += r.state != SPEECH_TEXT || strcmp(r.text, want);
    }
    check(!wrong, "a mark never goes without its letter, and other characters are no marks");
}

// servers that never stop. It must end, and no byte may cost more than the ones before
static void test_endless(void)
{
    static const struct { const char *what, *start, *more, *wrong; } endless[] = {
        { "a first line without end", "", "HTTP/1.1 200 ", "the answer is too long" },
        { "headers without end", OK, "X-Y: z\r\n", "the answer is too long" },
        { "\"wait\" without end", "", "HTTP/1.1 100 Continue\r\n\r\n", "the answer is too long" },
        { "blanks without end", JSON, "  \r\n", "the answer is too long" },
        { "a text without end", JSON "{\"text\":\"", "hello ", "the answer is too long" },
        { "a list without end", JSON "{\"a\":[1", ",1", "the answer is too long" },
        { "chunks without end", OK "Transfer-Encoding: chunked\r\n\r\n1\r\n{", "\r\n1\r\n ", "the answer is too long" },
        { "the end of a line that does not come", OK "Transfer-Encoding: chunked\r\n\r\n1;", "x", "the answer is too long" },
        { "brackets without end", JSON "{\"a\":", "[", NO_JSON },
        { "zeros", "", "\0\0\0\0", "the answer is too long" },
    };
    for (size_t i = 0; i < sizeof endless / sizeof *endless; i++) {
        struct speech_answer a;
        char to[50];
        size_t more = endless[i].more[0] ? strlen(endless[i].more) : 4;
        long long sent = 0;
        speech_listen(&a, to, sizeof to);
        speech_read(&a, endless[i].start, strlen(endless[i].start));
        while (speech_read(&a, endless[i].more, more) == SPEECH_WAITS && sent < 10 << 20) sent += (long long)more;
        check(a.state == SPEECH_WRONG && !strcmp(a.wrong, endless[i].wrong) && !*to && sent <= 1 << 20, endless[i].what);
    }
}

static void test_large(void)                                   // almost a megabyte before the text
{
    struct speech_answer a;
    char to[10] = "x";
    static char blanks[1000];
    memset(blanks, ' ', sizeof blanks);
    speech_listen(&a, to, sizeof to);
    check(!*to, "no text before the answer");
    speech_read(&a, JSON, sizeof JSON - 1);
    for (int i = 0; i < 1048; i++) speech_read(&a, blanks, sizeof blanks);
    check(speech_read(&a, "{\"text\":\"a\"}", 12) == SPEECH_TEXT && !strcmp(to, "a"), "a megabyte of blanks, and then the text");
}

static void test_deep(void)
{
    char deep[600];
    for (int most = 62; most < 66; most++) {                   // brackets inside of the first one
        int n = sprintf(deep, JSON "{\"a\":");
        for (int i = 0; i < most; i++) deep[n++] = i % 3 ? '[' : '{', n += i % 3 ? 0 : sprintf(deep + n, "\"b\":");
        deep[n++] = '1';
        for (int i = most; i-- > 0;) deep[n++] = i % 3 ? ']' : '}';
        n += sprintf(deep + n, ",\"text\":\"a\"}");
        struct result r = answer(deep, (size_t)n, 20, 2);
        if (most == 63) check(r.state == SPEECH_TEXT && !strcmp(r.text, "a"), "brackets in brackets, 64 deep");
        if (most == 64) check(r.state == SPEECH_WRONG && !strcmp(r.wrong, NO_JSON), "65 are too many");
    }
}

// ---- the request

static const char wanted_head[] =
    "POST /v1/audio/transcriptions HTTP/1.1\r\nHost: 192.0.2.7:8000\r\nUser-Agent: rpi-flow-baremetal\r\nAccept: application/json\r\nConn"
    "ection: close\r\n"
    "Content-Type: multipart/form-data; boundary=flow-7c1f0e5a93d84b62\r\nContent-Length: 281\r\n\r\n"
    "--flow-7c1f0e5a93d84b62\r\nContent-Disposition: form-data; name=\"model\"\r\n\r\nthe one\r\n"
    "--flow-7c1f0e5a93d84b62\r\nContent-Disposition: form-data; name=\"file\"; filename=\"phrase.wav\"\r\nContent-Type: audio/wav\r\n\r\n"
    "RIFF\x2a\0\0\0WAVEfmt \x10\0\0\0\1\0\1\0\x80\x3e\0\0\0\x7d\0\0\2\0\x10\0data\6\0\0\0";
static const char wanted_tail[] = "\r\n--flow-7c1f0e5a93d84b62--\r\n";

static void test_request(void)
{
    static const int16_t sound[3] = { 1, -2, 0x1234 };
    static const char bytes[] = "\1\0\xfe\xff\x34\x12";
    char wanted[2000], got[2000];
    size_t n = 0, wanted_n = 0;
    struct speech_request r;
    const void *from;
    memcpy(wanted, wanted_head, wanted_n = sizeof wanted_head - 1);
    memcpy(wanted + wanted_n, bytes, 6), wanted_n += 6;
    memcpy(wanted + wanted_n, wanted_tail, sizeof wanted_tail - 1), wanted_n += sizeof wanted_tail - 1;
    int16_t *exact = malloc(sizeof sound);                     // one sample too far is noticed
    memcpy(exact, sound, sizeof sound);
    bool asked = speech_ask(&r, "192.0.2.7", 8000, "/v1/audio/transcriptions", "the one", exact, 3);
    for (size_t k; (k = speech_bytes(&r, n, &from)); n += k) {
        if (k > 5) k = 1 + (size_t)rand() % 5;                 // the network takes as much as it likes
        memcpy(got + n, from, k);
    }
    check(asked && n == wanted_n && r.n == n && !memcmp(got, wanted, n), "the request, byte for byte");
    int wrong = 0;
    // whatever was sent already: exactly the rest of a part comes, and it is never empty before the end
    for (size_t sent = 0; sent <= wanted_n; sent++) {
        const size_t k = speech_bytes(&r, sent, &from), end = sent < r.head_n ? r.head_n : sent < r.head_n + 6 ? r.head_n + 6 : wanted_n;
        wrong += k != end - sent || memcmp(from, wanted + sent, k);
    }
    check(!wrong && !speech_bytes(&r, wanted_n + 1, &from), "from wherever it goes on");
    const char *body = strstr(got, "\r\n\r\n") + 4;
    check(atoi(strstr(got, "Content-Length: ") + 16) == (int)(n - (size_t)(body - got)), "its length");
    if (failed) printf("%.*s\n", (int)n, got);
    free(exact);

    char longest[200], host[80];
    memset(longest, 'x', sizeof longest);
    longest[0] = '/', longest[99] = 0;
    memset(host, 'h', sizeof host);
    host[63] = 0;
    check(speech_ask(&r, host, 65535, longest, "model", sound, 320000) && r.head_n < sizeof r.head,
        "the longest names that flow.txt takes");
    longest[99] = 'x', longest[199] = 0;
    char many[600];
    memset(many, 'm', sizeof many);
    many[599] = 0;
    static const char *const bad[] = { "a b", "a\r\nX: y", "a\n", "\x80", "\x7f" };
    bool any = speech_ask(&r, host, 65535, longest, many, sound, 3) || r.n || speech_bytes(&r, 0, &from);
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        char path[20];
        snprintf(path, sizeof path, "/%s", bad[i]);
        any |= speech_ask(&r, bad[i], 80, "/", "m", sound, 3) || speech_ask(&r, "h", 80, path, "m", sound, 3) || speech_bytes(&r, 0, &from);
        if (i) any |= speech_ask(&r, "h", 80, "/", bad[i], sound, 3);
    }
    any |= speech_ask(&r, "", 80, "/", "", sound, 3) || speech_ask(&r, "h", 80, "x", "", sound, 3)
        || speech_ask(&r, "h", 0, "/", "", sound, 3);
    check(speech_ask(&r, "!~", 1, "/!~", "!~", sound, 3), "the first and the last character that a name may have");
    any |= speech_ask(&r, "h", 65536, "/", "", sound, 3) || speech_ask(&r, "h", 80, "/", "", sound, -1);
    check(!any, "names that would change the request, or do not fit, are not sent");
    check(speech_ask(&r, "h", 80, "/", "", NULL, 0) && r.n == r.head_n + sizeof wanted_tail - 1, "a phrase without a sample");
}

int main(int argc, char **argv)
{
    if (argc > 1) {                                            // two bytes before each answer: see fuzz-speech.c
        for (int i = 0; i < CASES; i++) {
            char name[1000];
            snprintf(name, sizeof name, "%s/speech-%d", argv[1], i);
            FILE *f = fopen(name, "wb");
            if (!f) return perror(name), 1;
            fputc(cases[i].room ? (int)cases[i].room : 200, f);
            fputc(i, f);
            fwrite(cases[i].answer, 1, cases[i].n ? cases[i].n : strlen(cases[i].answer), f);
            fclose(f);
        }
        return 0;
    }
    test_request();
    test_answers();
    test_marks();
    test_endless();
    test_large();
    test_deep();
    printf(failed ? "FAILED\n" : "all ok\n");
    return failed;
}
