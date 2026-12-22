from pathlib import Path
import re, statistics as st, subprocess as sp, tempfile, sys
import openpyxl

root = Path(__file__).resolve().parents[1]
source = (root/'User/demo.c').read_text(encoding='gbk')
presentation = source[source.index('static void present('):source.index('static void run_continuous(')]
mock = r'''
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include "range_filter.h"
static int buzz, led;
static unsigned tick, x=132, y=266;
static char value[32], state[32];
#define BLUE 1
#define BLACK 2
#define RED 3
#define BEEP(b) (buzz=(b))
#define LED0(b) (led=!(b))
#define LED0_TOGGLE() (led=!led)
#define HAL_GetTick() tick
static void lcd_show_string(int a,int b,int w,int h,int size,char *s,int c){
    assert(a>=0 && b>=0 && a+w<=480 && b+h<=800 && strlen(s)*size/2<=w);
    assert(strlen(s)==(size==32?9:13));
    strcpy(size==32?value:state,s);
    if (buzz) assert(c==RED);
}
''' + presentation + r'''
int main(void){
    unsigned raw,status;
    while(scanf("%u %u",&raw,&status)==2){
        tick+=50;
        process_sample(status,raw);
        printf("%s|%s|%d|%d\n",value,state,buzz,led);
    }
    return 0;
}
'''

def run(rows):
    data = ''.join(f'{v} {s}\n' for v,s in rows)
    lines = sp.run([exe], input=data, text=True, stdout=sp.PIPE, check=True).stdout.splitlines()
    lines = [line for line in lines if line]
    assert len(lines)==2*len(rows)
    result=[]
    for a,b in zip(lines[::2],lines[1::2]):
        mm,valid,alarm=map(int,re.search(r'filtered=(\d+) mm valid=(\d) alarm=(\d)',a).groups())
        lcd,state,buzz,led=b.split('|')
        assert lcd==('%4d.%d cm'%(mm//10,mm%10) if mm else '  --.- cm')
        assert alarm==int(buzz)
        result.append((mm,valid,alarm,state.strip(),int(led)))
    return result

with tempfile.TemporaryDirectory() as tmp:
    src=Path(tmp)/'mock.c'
    src.write_text(mock,encoding='utf8')
    exe=Path(tmp)/'test.exe'
    sp.run(['gcc','-std=c11','-Wall','-Werror','-I',root/'User',src,root/'User/range_filter.c','-o',exe],check=True)
    step=run([(100,0)]*15+[(49,0)]*14+[(100,0)]*8)
    assert step[17][0]==49 and step[18][2:] == (1,'TOO CLOSE',1)
    assert not step[22][4] and step[26][4] and step[31][2]==0
    for mm in range(50, 56):
        assert all(not r[2] for r in run([(mm,0)]*20))
    band=run([(49,0)]*10 + [(50,0)]*15 + [(54,0)]*15 + [(55,0)]*15 + [(51,0)]*15)
    assert all(r[2] for r in band[5:40])
    release=next(i for i,r in enumerate(band) if r[0]>=55)
    assert all(r[2] for r in band[5:release])
    assert not any(r[2] for r in band[release:])
    assert all(not r[2] for r in run([(100,0)]*10+[(1,0)]+[(100,0)]*10))
    loss=run([(49,0)]*8+[(10,4),(8190,0),(0,0),(100,0)])
    assert loss[8][3]=='HOLD' and loss[9][2] and loss[10]==(0,0,0,'INVALID RANGE',0)
    assert loss[11]==(100,1,0,'NORMAL',0)
    assert not any(r[2] for r in run([(10,4)]*20))
    print('PASS: threshold, isolated spike, LED toggling, invalid status, recovery, LCD and buzzer')
    book=openpyxl.load_workbook(sys.argv[1],read_only=True)
    raw=[int(re.fullmatch(r'Distance:\s*(\d+)mm\s*',v)[1]) for v, in book['Sheet1'].values]
    book.close()
    # The historical serial capture contains no RangeStatus.
    replay=run([(v,0) for v in raw])
    print('rows',len(raw),'rejected',sum(not r[1] for r in replay))
    out=[r[0] for r in replay]
    alarms=[i+1 for i,r in enumerate(replay) if r[2] and (not i or not replay[i-1][2])]
    stops = [i+1 for i in range(1,len(replay)) if not replay[i][2] and replay[i-1][2]]
    print('alarm start rows',alarms,'off rows',stops,'last frame',replay[-1])
    print('first alarm samples',[(i, raw[i-1], replay[i-1]) for i in alarms])
    for l,h in [(1,600),(1001,1200),(1801,2400),(3201,3400)]:
        a,b=raw[l-1:h],out[l-1:h]
        print(l,h,'sd',round(st.pstdev(a),2),round(st.pstdev(b),2),'medians',st.median(a),st.median(b),'filtered range',min(b),max(b))
