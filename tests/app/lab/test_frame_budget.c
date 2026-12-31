#include "frame_budget.h"
#include <stdio.h>
#define CHECK(test) do { if (!(test)) {fprintf(stderr,"line %d: %s\n",__LINE__,#test);return 1;} } while (0)

int main(void) {
    char a[] = {0,0,1,0x42}, b[] = {1,2,3,4};
    unsigned char scratch[8] = {0};
    LENTRY first = {.length=4,.data=a}, last = {.length=4,.data=b};
    CHECK(lab_frame_data(&first,4,NULL,0,true)==(unsigned char *)a);
    CHECK(lab_frame_data(&first,4,scratch,8,false)==scratch && !memcmp(scratch,a,4));
    CHECK(!lab_frame_data(&first,3,scratch,8,true));
    CHECK(!lab_frame_data(&first,LAB_FRAME_LIMIT+1u,scratch,8,true));
    CHECK(!lab_frame_data(NULL,4,scratch,8,true));
    first.next=&last;
    CHECK(lab_frame_data(&first,8,scratch,8,true)==scratch);
    CHECK(!memcmp(scratch,a,4) && !memcmp(scratch+4,b,4));
    CHECK(!lab_frame_data(&first,8,scratch,7,true));
    CHECK(!lab_frame_data(&first,7,scratch,8,true));
    last.length=-1;
    CHECK(!lab_frame_data(&first,8,scratch,8,true));
    last.length=4; last.data=NULL;
    CHECK(!lab_frame_data(&first,8,scratch,8,true));
    CHECK(!lab_frame_data(&last,4,scratch,8,true));
    CHECK(lab_guard_pause(-1,8,0)==-1 && lab_guard_pause(5,0,999)==1);
    CHECK(lab_guard_pause(5,0,1000)==0 && lab_guard_pause(0,0,0)==0);
    unsigned hold=lab_guard_hold(0,8000);
    for (int i=0;i<8;i++) {
        CHECK(!lab_guard_pause(2,hold,0));
        hold=lab_guard_hold(hold,7999);
    }
    CHECK(lab_guard_pause(2,hold,0)==1);
    CHECK(!lab_late_frame(16666,60) && lab_late_frame(16667,60));
    CHECK(!lab_late_frame(16667,30) && !lab_late_frame(100000,0));
    return 0;
}
