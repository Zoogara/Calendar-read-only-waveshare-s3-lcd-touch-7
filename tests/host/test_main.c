#include "test.h"

int t_checks, t_failed;

void test_rss(void);
void test_ics(void);
void test_wind(void);
void test_warn(void);
void test_auth(void);
void test_urldecode(void);
void test_jwt(void);
void test_urlenc(void);
void test_timefmt(void);
void test_eventtext(void);
void test_setcrypt(void);
void test_radar(void);
void test_radardata(void);
void test_radarpng(void);
void test_readlater(void);

int main(void)
{
    test_rss();
    test_ics();
    test_wind();
    test_warn();
    test_auth();
    test_urldecode();
    test_jwt();
    test_urlenc();
    test_timefmt();
    test_eventtext();
    test_setcrypt();
    test_radar();
    test_radardata();
    test_radarpng();
    test_readlater();
    printf("\n%d checks, %d failed\n", t_checks, t_failed);
    return t_failed ? 1 : 0;
}
