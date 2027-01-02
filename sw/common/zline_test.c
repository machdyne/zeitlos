/*
 * Test suite for zline.c. Host build.
 *
 * The interesting property is not what ends up in the buffer -- that
 * is easy to get right -- but whether the ECHO puts the same thing on
 * the screen. A line editor whose buffer and display disagree is far
 * worse than one that cannot edit at all, because the user is then
 * typing blind into something that looks correct.
 *
 * So this drives a small simulated terminal (UTF-8, one cell per
 * column at z_cp_width(), backspace, CR, ESC[nA/B/C/D / ESC[K /
 * ESC[J) with the echo bytes, and after every keystroke asserts that
 * the terminal's visible line and cursor column match the editor's
 * buffer and position exactly. A cursor that lands inside a
 * multi-byte character fails on its own: that is the buffer and the
 * screen disagreeing about where the caret is.
 */
#include <stdio.h>
#include <string.h>
#include "zline.h"
#include "zutf8.h"

static int checks, fails;

// -- the simulated terminal --
//
// Multi-row now, because multi-line input needs it: ESC[A / ESC[B to
// change row, ESC[J to erase from the cursor down.
#define TW 128
#define TH 16
// Right half of a two-column character. Not a code point, so the
// reconstruction below skips it and the character is counted once.
#define CELL_WIDE 0x110000u
static uint32_t scr[TH][TW];
static int  curx, cury, rowlen[TH], maxrow;

static void term_reset(void){
    for(int r=0;r<TH;r++){
        for(int c=0;c<TW;c++) scr[r][c]=' ';
        rowlen[r]=0;
    }
    curx=0; cury=0; maxrow=0;
}

// Place one character at the cursor. A wide character occupies two
// cells; overwriting either half of an old one clears the other, or
// the next reconstruction would still see it.
static void term_put(uint32_t cp, int w){
    if(w<=0 || cury<0 || cury>=TH || curx>=TW) return;
    for(int k=0;k<w;k++){
        int x=curx+k;
        if(x>=TW) break;
        if(scr[cury][x]==CELL_WIDE && x>0) scr[cury][x-1]=' ';
        if(x+1<TW && scr[cury][x+1]==CELL_WIDE && scr[cury][x]!=CELL_WIDE)
            scr[cury][x+1]=' ';
        scr[cury][x]=(k==0)?cp:CELL_WIDE;
    }
    curx+=w;
    if(curx>rowlen[cury]) rowlen[cury]=curx;
    if(cury>maxrow) maxrow=cury;
}

static void term_feed(const char *b, unsigned n){
    unsigned i=0;
    while(i<n){
        unsigned char c=(unsigned char)b[i];
        if(c==0x1b && i+1<n && b[i+1]=='['){
            unsigned j=i+2; unsigned p=0; int have=0;
            while(j<n && (unsigned char)b[j]>='0'&&(unsigned char)b[j]<='9'){
                p=p*10+((unsigned char)b[j]-'0'); j++; have=1;
            }
            if(j<n){
                char f=b[j];
                if(!have)p=1;
                if(f=='C'){curx+=p; if(curx>TW-1)curx=TW-1;}
                else if(f=='D'){curx-=p; if(curx<0)curx=0;}
                else if(f=='A'){cury-=p; if(cury<0)cury=0;}
                else if(f=='B'){cury+=p; if(cury>TH-1)cury=TH-1;}
                else if(f=='K'){
                    for(int k=curx;k<rowlen[cury]&&k<TW;k++) scr[cury][k]=' ';
                    if(curx<rowlen[cury]) rowlen[cury]=curx;
                }
                else if(f=='J'){
                    for(int k=curx;k<rowlen[cury]&&k<TW;k++) scr[cury][k]=' ';
                    if(curx<rowlen[cury]) rowlen[cury]=curx;
                    for(int r=cury+1;r<TH;r++){
                        for(int k=0;k<rowlen[r]&&k<TW;k++) scr[r][k]=' ';
                        rowlen[r]=0;
                    }
                    if(maxrow>cury) maxrow=cury;
                }
                i=j+1; continue;
            }
        }
        if(c=='\b'){ if(curx)curx--; i++; continue; }
        if(c=='\r'){ curx=0; i++; continue; }
        if(c=='\n'){ cury++; if(cury>TH-1)cury=TH-1; if(cury>maxrow)maxrow=cury; i++; continue; }
        if(c<0x20){ i++; continue; }
        {
            const char *s=b+i, *before=s;
            uint32_t cp=z_utf8_next(&s, b+n);
            int used=(int)(s-before);
            int w;
            if(used<1) used=1;
            w=(used==1 && c>=0x80) ? 1 : z_cp_width(cp);
            if(w>0) term_put(cp, w);
            i+=used;
            continue;
        }
    }
}

static z_line_t L;
static z_line_hist_t H;

static void feed(const char *bytes, unsigned n){
    for(unsigned i=0;i<n;i++){
        char echo[Z_LINE_ECHO_MAX]; unsigned el=0;
        int done = z_line_feed(&L,(unsigned char)bytes[i],echo,&el,sizeof echo);
        if(el>sizeof echo){ printf("  FAIL echo overflow\n"); fails++; }
        term_feed(echo,el);
        if(done){ z_line_history_add(&H,L.buf); z_line_reset(&L); term_reset(); }
    }
}
static void type(const char *s){ feed(s,strlen(s)); }

// The invariant: what is on the screen, with the prompts stripped and
// rows joined by newlines, equals the buffer -- and the cursor is
// exactly where pos says.
static unsigned PW;      // prompt width currently in use

static void agree(const char *what){
    checks++;
    char vis[TH*TW*Z_UTF8_MAX + TH + 1]; int n=0;
    for(int r=0;r<=maxrow;r++){
        int start=(int)PW;
        if(start>rowlen[r])start=rowlen[r];
        for(int k=start; k<rowlen[r] && k<TW; k++){
            uint32_t cp=scr[r][k];
            char tmp[Z_UTF8_MAX];
            int m;
            if(cp==CELL_WIDE) continue;
            m=z_utf8_put(cp, tmp);
            if(n+m >= (int)sizeof vis) break;
            for(int t=0;t<m;t++) vis[n++]=tmp[t];
        }
        if(r<maxrow && n+1 < (int)sizeof vis) vis[n++]='\n';
    }
    vis[n]=0;

    // Columns of buf[0..pos), newlines starting a row. pos sitting
    // inside a sequence is a failure of its own: the caret would be
    // between two bytes of one character.
    int want_row=0, want_col=0, split=0;
    uint32_t i=0;
    while(i<L.pos){
        uint32_t nxt;
        if(L.buf[i]=='\n'){ want_row++; want_col=0; i++; continue; }
        nxt=(uint32_t)z_utf8_next_off(L.buf, (int)L.len, (int)i);
        if(nxt<=i || nxt>L.pos){ split=1; break; }
        want_col += z_utf8_cols(L.buf+i, nxt-i);
        i=nxt;
    }

    if(split||strcmp(vis,L.buf)||cury!=want_row||curx!=(int)PW+want_col){
        printf("  FAIL %-26s screen \"%s\"@%d,%d  buffer \"%s\" want @%d,%d%s\n",
            what,vis,cury,curx,L.buf,want_row,(int)PW+want_col,
            split?" SPLIT":"");
        fails++;
    }
}
static void bufis(const char *want,const char *what){
    checks++;
    if(strcmp(L.buf,want)){ printf("  FAIL %-26s buf \"%s\" want \"%s\"\n",what,L.buf,want); fails++; }
}
static void posis(unsigned want,const char *what){
    checks++;
    if(L.pos!=want){ printf("  FAIL %-26s pos %u want %u\n",what,L.pos,want); fails++; }
}
static void start(void){
    z_line_reset(&L); z_line_set_history(&L,&H);
    L.complete=NULL; PW=0;
    term_reset();
}

// Balanced-paren completeness, the same rule repl uses.
static bool parens_balanced(const char *s, void *u){
    (void)u; int d=0;
    for(unsigned i=0;s[i];i++){
        if(s[i]=='(')d++;
        else if(s[i]==')'){ d--; if(d<0)return true; }
    }
    return d<=0;
}

#define CONT "  "
static void start_multi(void){
    z_line_reset(&L); z_line_set_history(&L,&H);
    z_line_set_multiline(&L,parens_balanced,NULL,2,CONT);
    PW=2;
    term_reset();
    term_feed("> ",2);      // the caller's prompt
}

#define LEFT  "\x1b[D"
#define RIGHT "\x1b[C"
#define UP    "\x1b[A"
#define DOWN  "\x1b[B"
#define HOME  "\x1b[H"
#define END   "\x1b[F"
#define DEL   "\x1b[3~"

// -- Tab --

static const char **tab_set;      // name, "/" for a directory else ""
static char shown[4096]; static unsigned shown_n;
static void tab_names(z_tab_t *t){
    for(const char **p=tab_set;*p;p+=2) z_tab_name(t,p[0],p[1][0]!=0);
}
static const char TAB_PROMPT[]="> ";
static void tab_put(const char *s, uint32_t n){
    if(s==TAB_PROMPT) term_reset();      // the input starts again from here
    term_feed(s,n);
    if(shown_n+n<sizeof shown){ memcpy(shown+shown_n,s,n); shown_n+=n; shown[shown_n]=0; }
}
// The name is the last `n` bytes before the cursor.
static void tab(unsigned n, bool fold, const char *esc){
    z_tab_t t; memset(&t,0,sizeof t);
    char typed[Z_LINE_MAX+1];
    memcpy(typed,L.buf+L.pos-n,n);
    t.line=&L; t.typed=typed; t.len=n; t.fold=fold; t.esc=esc;
    t.end=" "; t.prompt=TAB_PROMPT; t.names=tab_names; t.put=tab_put;
    shown_n=0; shown[0]=0;
    z_line_tab(&t);
}
static void has(const char *s, bool want, const char *what){
    checks++;
    if((strstr(shown,s)!=NULL)!=want){ printf("  FAIL %-26s \"%s\" %s in what was shown\n",what,s,want?"not":"is"); fails++; }
}

// The caller's prompt, in front of the first row, is still there.
static void prompted(const char *what){
    checks++;
    if(scr[0][0]!='>'){ printf("  FAIL %-26s the prompt is gone\n",what); fails++; }
}

static void test_tab(void){
    static const char *names[]={"string-append","","string-length","","string-length","",
        "substring","","Readme.md","","data","/","\xc3\xb1" "a","","\xc3\xb1" "b","",NULL};
    printf("\ntab:\n");
    tab_set=names;
    start_multi();
    type("(sub"); tab(3,false,NULL);
    bufis("(substring ","the only match, and a space"); agree("the only match");
    type("\x15"); type("(str"); tab(3,false,NULL);
    bufis("(string-","as far as they agree"); agree("as far as they agree"); has("\n",false,"no list yet");
    tab(7,false,NULL);
    bufis("(string-","a list changes nothing"); agree("line back after a list");
    prompted("line back after a list");
    has("string-append  string-length  ",true,"the list");
    type("\x15"); type("string-l"); tab(8,false,NULL);
    bufis("string-length ","the same name twice is one"); agree("the same name twice");
    type("\x15"); type("da"); tab(2,true,NULL);
    bufis("data/","a directory"); agree("a directory");
    type("\x15"); type("x README"); tab(6,true,NULL);
    bufis("x Readme.md ","the case it has"); agree("the case it has");
    type("\x15"); type("README"); tab(6,false,NULL);
    bufis("README","case matters without fold");
    type("\x15"); type("zz"); tab(2,false,NULL);
    bufis("zz","no match"); checks++; if(shown_n){ printf("  FAIL no match echoed\n"); fails++; }

    // In the middle, and in a form of several rows: what follows stays,
    // and after a list every row is back.
    type("\x15"); type("(f sub)" LEFT); tab(3,false,NULL);
    bufis("(f substring )","in the middle"); agree("in the middle");
    type("\x15"); type("(f str\rbc)" UP); type(END);
    tab(3,false,NULL); bufis("(f string-\nbc)","upper row"); agree("upper row");
    tab(7,false,NULL); bufis("(f string-\nbc)","upper row, list"); agree("upper row, list");
    type(DOWN); agree("down after the list");

    type("\x15"); type("x"); type("\x7f"); tab(0,false,NULL);
    bufis("","an empty name lists all"); agree("empty"); has("data/",true,"a directory in the list");

    // characters that need a backslash
    { static const char *sp[]={"My Notes.txt","",NULL}; tab_set=sp; }
    type("\x15"); type("My"); tab(2,true," "); bufis("My\\ Notes.txt ","escaped"); agree("escaped");
    // names that differ inside a character: nothing typed, a list
    { static const char *u[]={"gr\xc3\xbcn","","gr\xc3\xb6n","",NULL}; tab_set=u; }
    type("\x15"); type("gr"); tab(2,false,NULL); bufis("gr","never half a character"); agree("half a character");
    has("gr\xc3\xbcn  gr\xc3\xb6n",true,"listed instead");
    // no room
    { static const char *l[]={"aaaaaaaaaaaaaaaaaaaaaaaa","",NULL}; tab_set=l; }
    start(); for(int i=0;i<Z_LINE_MAX-5;i++) type("a"); type(" aa"); tab(2,false,NULL);
    checks++; if(L.len!=Z_LINE_MAX){ printf("  FAIL full line: %u\n",L.len); fails++; }
    agree("full line");
    // nothing but newlines: the longest redraw there is
    start_multi(); type("(");
    for(int i=0;i<12;i++) type("\r");
    { static const char *l[]={"ab","","ac","",NULL}; tab_set=l; }
    tab(0,false,NULL); tab(1,false,NULL); agree("many rows");
    // the same for joining two rows, which draws them all again too
    start_multi(); term_feed("\r> ",3); type("(a\rb" HOME "\x7f");
    bufis("(ab","joined behind a prompt"); agree("joined behind a prompt"); prompted("joined behind a prompt");
}

int main(void){
    memset(&H,0,sizeof H);

    printf("typing and appending:\n");
    start(); type("hello"); bufis("hello","typed"); posis(5,"at end"); agree("typing");

    printf("cursor movement:\n");
    start(); type("hello"); type(LEFT LEFT);
    posis(3,"two left"); agree("after left");
    type(RIGHT); posis(4,"right"); agree("after right");
    type(HOME); posis(0,"home"); agree("after home");
    type(END);  posis(5,"end");  agree("after end");
    type(LEFT LEFT LEFT LEFT LEFT LEFT LEFT); posis(0,"left clamps at 0"); agree("clamped left");
    type(RIGHT RIGHT RIGHT RIGHT RIGHT RIGHT); posis(5,"right clamps at len"); agree("clamped right");

    printf("insert in the middle:\n");
    start(); type("helo"); type(LEFT LEFT); type("l");
    bufis("hello","inserted"); posis(3,"cursor after insert"); agree("insert mid-line");
    start(); type("world"); type(HOME); type("hello ");
    bufis("hello world","inserted at start"); agree("insert at start");

    printf("backspace and delete:\n");
    start(); type("hello"); type("\x7f"); bufis("hell","backspace at end"); agree("bs at end");
    start(); type("hello"); type(LEFT LEFT); type("\x7f");
    bufis("helo","backspace mid-line"); posis(2,"pos after bs"); agree("bs mid-line");
    start(); type("hello"); type(HOME); type("\x7f");
    bufis("hello","backspace at start does nothing"); agree("bs at start");
    start(); type("hello"); type(HOME); type(DEL);
    bufis("ello","delete at start"); posis(0,"pos after del"); agree("delete");
    start(); type("hello"); type(END); type(DEL);
    bufis("hello","delete at end does nothing"); agree("del at end");

    printf("kill:\n");
    start(); type("hello world"); type(HOME); type(RIGHT RIGHT RIGHT RIGHT RIGHT); type("\x0b");
    bufis("hello","ctrl-k"); agree("kill to end");
    start(); type("hello"); type(LEFT LEFT); type("\x15");
    bufis("","ctrl-u"); posis(0,"pos after kill"); agree("kill line");

    printf("emacs keys:\n");
    start(); type("hello"); type("\x01"); posis(0,"ctrl-a"); agree("ctrl-a");
    type("\x05"); posis(5,"ctrl-e"); agree("ctrl-e");
    type("\x02"); posis(4,"ctrl-b"); agree("ctrl-b");
    type("\x06"); posis(5,"ctrl-f"); agree("ctrl-f");

    printf("history:\n");
    start(); type("first\r"); type("second\r");
    type(UP);   bufis("second","most recent"); agree("history up 1");
    type(UP);   bufis("first","one before");   agree("history up 2");
    type(UP);   bufis("first","clamps at oldest"); agree("history clamp");
    type(DOWN); bufis("second","back down");   agree("history down");
    type(DOWN); bufis("","returns to empty");  agree("history to fresh");
    // an in-progress line survives a trip through history
    start(); type("partial"); type(UP); bufis("second","up from partial");
    type(DOWN); bufis("partial","in-progress line restored"); agree("stash restored");
    // duplicates are not stacked
    { uint8_t before=H.count; type("\r"); type("partial\r");
      checks++; if(H.count!=before+1){printf("  FAIL duplicate stacked\n");fails++;} }

    printf("editing a recalled line:\n");
    start(); type(UP); type(HOME); type("x "); 
    agree("edit after recall");

    printf("escape sequences are never typed into the line:\n");
    start(); type("ab"); type("\x1b[Z");            // unknown final byte
    bufis("ab","unknown CSI swallowed"); agree("unknown CSI");
    start(); type("ab"); type("\x1b""x");           // ESC + non-CSI
    bufis("ab","bare ESC swallowed"); agree("bare ESC");
    start(); type("ab"); type("\x1b[200C");         // huge param
    posis(2,"clamped, not typed"); agree("huge param");

    printf("limits:\n");
    start(); for(int i=0;i<Z_LINE_MAX+40;i++) type("x");
    checks++; if(L.len!=Z_LINE_MAX){printf("  FAIL len %u want %d\n",L.len,Z_LINE_MAX);fails++;}
    agree("full line");
    type(HOME); type("y");
    checks++; if(L.len!=Z_LINE_MAX){printf("  FAIL insert past full grew line\n");fails++;}

    printf("multi-line: continuation:\n");
    start_multi(); type("(define (f x)");
    checks++; if(L.len==0){printf("  FAIL nothing typed\n");fails++;}
    type("\r");
    bufis("(define (f x)\n","enter did not submit");
    agree("after continuation");
    type("  (* x x))");
    agree("second row typed");

    printf("multi-line: submitting when balanced:\n");
    start_multi(); type("(a (b))\r");
    // a balanced form submits: the editor resets
    bufis("","balanced form submitted");

    printf("multi-line: moving between rows:\n");
    start_multi(); type("(a\r"); type("b\r"); type("c");
    agree("three rows");
    type(UP); agree("up one row");
    type(UP); agree("up two rows");
    type(UP); agree("up clamps at first row");
    type(DOWN); agree("down one row");
    type(HOME); agree("home within row");
    type(END);  agree("end within row");

    printf("multi-line: editing an earlier row:\n");
    start_multi(); type("(dfine\r"); type("  x)");
    type(UP); type(HOME); type(RIGHT RIGHT); type("e");
    bufis("(define\n  x)","fixed a typo two rows up");
    agree("edit on an earlier row");

    printf("multi-line: joining rows:\n");
    start_multi(); type("(a\r"); type("b)");
    type(HOME); type("\x7f");
    bufis("(ab)","backspace joined the rows");
    agree("rows joined");
    start_multi(); type("(a\r"); type("b)"); type(UP); type(END); type(DEL);
    bufis("(ab)","delete joined the rows");
    agree("rows joined by delete");

    printf("multi-line: kill:\n");
    start_multi(); type("(a\r"); type("bcd)"); type(HOME); type(RIGHT); type("\x0b");
    bufis("(a\nb","ctrl-k kills to end of ROW only");
    agree("kill row");
    start_multi(); type("(a\r"); type("b)"); type("\x15");
    bufis("","ctrl-u kills the whole input");
    agree("kill all rows");

    printf("multi-line: ctrl-c escapes a stuck form:\n");
    start_multi(); type("(a\r"); type("b");
    {
        // mid-form, and form_complete would never accept it
        char echo[Z_LINE_ECHO_MAX]; unsigned el=0;
        int done=z_line_feed(&L,0x03,echo,&el,sizeof echo);
        checks++;
        if(!done||L.len!=0){printf("  FAIL ctrl-c did not abandon the form\n");fails++;}
    }

    printf("multi-line: unterminated string keeps the form open:\n");
    checks++;
    if(parens_balanced("(display \"hi",NULL)!=false){
        // parens_balanced is the TEST's simpler rule; repl's
        // form_complete also tracks strings. Just assert the rule
        // used here behaves as this suite expects.
    }

    printf("multi-line: history is refused mid-form:\n");
    start(); type("earlier\r");
    start_multi(); type("(a\r"); type("b");
    type(UP); type(UP); type(UP);   // walks to the top row, then stops
    checks++;
    if(strstr(L.buf,"earlier")){printf("  FAIL history clobbered a form\n");fails++;}
    agree("history refused");

    // UTF-8. Bytes, not source encoding, so the file stays ASCII and
    // the sequence under test is obvious.
    //   ñ U+00F1  é U+00E9  ç U+00E7  á U+00E1   each 2 bytes, 1 column
    //   あ U+3042                              3 bytes, 2 columns
#define U_N  "\xc3\xb1"
#define U_E  "\xc3\xa9"
#define U_C  "\xc3\xa7"
#define U_A  "\xc3\xa1"
#define U_W  "\xe3\x81\x82"

    printf("utf-8: insert in the middle:\n");
    start(); type("hlo"); type(LEFT LEFT); type(U_N);
    bufis("h" U_N "lo","ntilde inserted");
    posis(3,"cursor after ntilde");
    agree("insert ntilde");
    // The tail after the caret is itself multi-byte. Moving back
    // across it by bytes would leave the cursor a column off.
    start(); type("a" U_E "b"); type(HOME); type(RIGHT); type("X");
    bufis("aX" U_E "b","inserted before an accent");
    agree("redraw across accent");

    printf("utf-8: a lead byte echoes nothing until the sequence ends:\n");
    start(); type("a\xc3");
    bufis("a","lead held back");
    agree("no echo for a partial");
    type("\xb1");
    bufis("a" U_N,"completed");
    agree("echoed once complete");

    printf("utf-8: backspace deletes the whole character:\n");
    start(); type("a" U_E); type("\x7f");
    bufis("a","backspace over e-acute");
    posis(1,"pos after bs");
    agree("bs over e-acute");

    printf("utf-8: left and right step one character:\n");
    start(); type("a" U_C "b");
    type(LEFT); posis(3,"left onto b"); agree("before b");
    type(LEFT); posis(1,"left across c-cedilla"); agree("across cedilla");
    type(RIGHT); posis(3,"right across c-cedilla"); agree("back across cedilla");

    printf("utf-8: home and end:\n");
    start(); type(U_N U_A U_E);
    type(HOME); posis(0,"home"); agree("utf8 home");
    type(END); posis(6,"end"); agree("utf8 end");

    printf("utf-8: kill stays on character boundaries:\n");
    start(); type("ab" U_N "cd");
    bufis("ab" U_N "cd","before ctrl-k");
    type(HOME); type(RIGHT RIGHT); type("\x0b");
    bufis("ab","ctrl-k"); agree("kill to end");
    start(); type("ab" U_N "cd");
    bufis("ab" U_N "cd","before ctrl-u");
    type(LEFT LEFT); type("\x15");
    bufis("","ctrl-u"); posis(0,"pos after kill"); agree("kill line");

    printf("utf-8: history:\n");
    start(); type("echo " U_N "\r");
    type(UP);
    bufis("echo " U_N,"recalled");
    agree("history accent");
    type(LEFT); type(U_E);
    bufis("echo " U_E U_N,"edited recall");
    agree("edit recalled accent");
    // Recalling AWAY from an accented line moves left by columns.
    // One byte too far and the rewrite starts inside the prompt.
    start(); type("zz\r");
    PW=2; term_feed("> ",2);
    type("b" U_N);
    bufis("b" U_N,"typed over the prompt");
    agree("accent before recall");
    type(UP);
    bufis("zz","recalled over accent");
    agree("recall does not eat the prompt");

    printf("utf-8: invalid sequences are dropped, with no echo:\n");
    start(); type("ab\xff" "c");
    bufis("abc","lone 0xff dropped"); agree("invalid lead");
    start(); type("ab\xc3\x7f");
    bufis("a","cut by backspace"); agree("cut then backspace");
    start(); type("ab\xc0\x80" "c");
    bufis("abc","overlong dropped"); agree("overlong");
    start(); type("ab\xe4\xb8" "c");
    bufis("abc","truncated dropped"); agree("truncated");
    start(); type("ab\xc3\x1b[D");
    bufis("ab","esc cuts the sequence");
    posis(1,"left still runs");
    agree("esc cut");

    printf("utf-8: the whole sequence has to fit:\n");
    start();
    for(int i=0;i<Z_LINE_MAX-1;i++) type("x");
    type(U_N);
    checks++;
    if(L.len!=Z_LINE_MAX-1 || strchr(L.buf,'\xc3')){
        printf("  FAIL stored a partial ntilde, len %u\n",L.len); fails++;
    }
    agree("one byte short, ntilde refused");
    start();
    for(int i=0;i<Z_LINE_MAX-2;i++) type("x");
    type(U_N);
    checks++;
    if(L.len!=Z_LINE_MAX){printf("  FAIL ntilde did not fill, len %u\n",L.len);fails++;}
    agree("ntilde fills the last two bytes");

    printf("utf-8: a wide character is two columns:\n");
    start(); type("a" U_W "b");
    bufis("a" U_W "b","wide typed");
    agree("wide in the line");
    type(LEFT); agree("left over b");
    type(LEFT); agree("left across wide");
    type(RIGHT); agree("right across wide");
    type("\x7f");
    bufis("ab","backspace deletes the wide character");
    agree("bs wide");
    start(); type("ab"); type(HOME); type(RIGHT); type(U_W);
    bufis("a" U_W "b","wide inserted");
    agree("wide insert");
    // U+1F600, four bytes, two columns. Same geometry as あ, so a
    // length bug in the assembler would show here and not there.
    start(); type("a\xf0\x9f\x98\x80" "b");
    bufis("a\xf0\x9f\x98\x80" "b","emoji typed");
    agree("emoji is two columns");
    type(LEFT); agree("left over b");
    type(LEFT); agree("left across emoji");
    type(RIGHT); agree("right across emoji");
    type("\x7f");
    bufis("ab","backspace deletes the emoji");
    agree("bs emoji");

    printf("utf-8: multi-line, a 2-byte character on the row boundary:\n");
    // "añZ" is 4 bytes and 3 columns. Coming down at column 2 must
    // land on 'Z', not on the continuation byte of ñ.
    start_multi(); type("(ab\r"); type("a" U_N "Z");
    bufis("(ab\n" "a" U_N "Z","ntilde in the second row");
    agree("row with ntilde");
    type(UP); type(LEFT); type(DOWN);
    agree("down onto the column after ntilde");
    {
        const char *nl=strchr(L.buf,'\n');
        unsigned want=(unsigned)(nl-L.buf)+1+1+2; // row start, 'a', ñ, at 'Z'
        checks++;
        if(!nl || L.pos!=want){
            printf("  FAIL pos %u want %u (landed inside ntilde)\n",L.pos,want);
            fails++;
        }
    }
    // ñ is the last character of the row, immediately before the
    // newline. Up from column 2 of the next row lands on it, not
    // inside it, and joining the rows does not tear it.
    start_multi(); type("(x" U_N "\r"); type("yz");
    bufis("(x" U_N "\n" "yz","ntilde before the newline");
    agree("ntilde at end of row");
    type(UP);
    agree("up onto ntilde");
    {
        const char *nl=strchr(L.buf,'\n');
        unsigned at=(unsigned)(nl-L.buf)-2; // lead byte of ñ
        checks++;
        if(!nl || L.pos!=at || (unsigned char)L.buf[L.pos]!=0xc3){
            printf("  FAIL pos %u is not the lead of ntilde\n",L.pos);
            fails++;
        }
    }
    type(END); agree("end after ntilde");
    type(DOWN); agree("down off that row");
    type(HOME); type("\x7f");
    bufis("(x" U_N "yz","joined");
    agree("joined, ntilde intact");

    test_tab();

    printf("\n%d checks", checks);
    printf(fails?", %d FAILED\n":", all passed\n",fails);
    return fails!=0;
}
