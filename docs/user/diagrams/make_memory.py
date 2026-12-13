"""Draw the memory article using the How GUI.Forms works conventions."""
from make_diagrams import FlowSvg, INK, ACC, GRN, RED, PUR, AMB, BAND, LINE, WHITE

def center(x,y,t,c=INK,b=False):
    s.text(x,y,t,14,c,'middle',b)

def box(x,y,w,t,c=ACC,h=40,sub=()):
    s.node(x,y,w,t,sub,c,h,subcol=INK)

s=FlowSvg(365)
s.header('STXlib allocator: release from a second thread','Eight positions in one word. Block 3 returns to the owner in two steps.')
for x,t,w,c in ((20,'Release address',156,PUR),(243,'Region and page',176,INK),(486,'Block index 3',174,ACC)):
    box(x,74,w,t,c)
for x in [176,419]: s.writes([(x,94),(x+67,94)],INK)
s.rect(20,133,640,220,BAND,LINE)
for x,t in [(244,'Held'),(400,'Published'),(556,'Collected')]:
    center(x+26,162,t,INK,True)
    for i in range(8):
        px=x-46+i*18
        center(px+9,190,str(i),ACC if i==3 else INK,i==3)
        for y,on,col in [(206,i==6 or (i==3 and x==556),GRN),(250,i==3 and x==400,PUR)]:
            s.rect(px,y,18,28,WHITE,col if on else LINE,0,2 if on else 1)
            center(px+9,y+19,str(int(on)),col if on else INK,on)
    s.rect(x+8,172,18,116,'none',ACC,3,1.4,'4 3')
s.writes([(573,114),(573,133)],ACC)
s.text(36,225,'Free word',fill=GRN,bold=True)
s.text(36,269,'Remote word',fill=PUR,bold=True)
s.text(36,309,'Writer',bold=True)
for x,t,c in [(270,'',INK),(426,'Other thread',PUR),(582,'Page owner',GRN)]:
    if t: center(x,309,t,c,True)
center(426,332,'Atomic OR',PUR)
center(582,332,'Merge',GRN)
s.out('gf-remote-release.svg','Block 3 moves from held to remote to free. Block 6 stays free throughout.')

s=FlowSvg(405)
s.header('A new row at the same address','Swapping B and C changes which row the old view finds at index 1.')
for x,t,seq in [(20,'Before reorder','ABC'),(427,'After reorder','ACB')]:
    center(x+116,81,t,INK,True)
    for i,v in enumerate(seq):
        xx=x+77*i
        s.rect(xx,99,77,42,BAND if i!=1 else WHITE,ACC if i==1 else LINE,0,2 if i==1 else 1)
        center(xx+38,126,v,ACC if i==1 else INK,True)
        center(xx+38,161,str(i))
    center(x+116,191,'Generation '+('7' if x==20 else '8'),PUR,True)
s.writes([(251,120),(427,120)],INK)
center(339,109,'Swap B and C')
box(20,237,231,'BorrowedSpan[1]',ACC)
box(427,237,231,'Current owner state',PUR)
s.reads([(251,257),(427,257)],PUR)
center(339,246,'7 ≠ 8',PUR,True)
s.reads([(542,237),(542,201)],PUR)
s.writes([(135,277),(135,318)],RED)
box(20,318,231,'Stale view',RED,60,['Stop before the read'])
box(427,318,231,'Plain span[1]',AMB,60,['Reads C in the same slot'])
s.reads([(658,348),(672,348),(672,91),(542,91),(542,99)],AMB)
center(339,339,'If converted',AMB)
center(339,358,'before the swap',AMB)
s.out('gf-loan.svg','A checked borrow detects the changed generation. A span made earlier has lost the stamp.')

s=FlowSvg(550)
s.header('Ownership after the window closes','Solid arrows keep a control alive. A dashed arrow observes it.')
for x,t in [(20,'Window owns the tree'),(365,'Application retains the editor')]:
    center(x+146,80,t,INK,True)
for x,t in [(20,'Window'),(365,'Application')]:
    box(x+75,101,144,t,INK)
    s.writes([(x+147,141),(x+147,180)],ACC)
box(95,180,144,'Root')
for x,t in [(20,'Toolbar'),(180,'Editor')]:
    box(x,258,134,t,ACC if x==20 else GRN)
    s.writes([(167,220),(167,238),(x+67,238),(x+67,258)],ACC)
box(440,180,144,'Editor',GRN)
box(440,258,144,'Text',GRN)
s.writes([(512,220),(512,258)],GRN)
s.reads([(584,278),(620,278),(620,200),(584,200)],PUR)
s.text(628,244,'Weak',fill=PUR)
box(180,324,134,'Text',GRN)
s.writes([(247,298),(247,324)],GRN)
s.rect(340,68,1,300,LINE,LINE,0)
center(512,337,'The toolbar and root are gone.')
center(512,358,'The editor keeps its children.',GRN)

s.rect(20,393,640,142,BAND,LINE)
s.text(36,419,'When a subscription keeps the editor alive',bold=True)
box(36,438,160,'Editor',GRN)
box(482,438,162,'Callback',PUR)
s.writes([(196,449),(482,449)],PUR)
center(339,442,'Owns the callback',PUR)
s.writes([(482,468),(196,468)],RED)
center(339,487,'Captures a strong reference',RED)
center(340,519,'A weak capture breaks the cycle. The callback locks it only for the call.')
s.out('gf-close.svg','The toolbar is released. An externally retained editor keeps its text. A callback can form a cycle.')
