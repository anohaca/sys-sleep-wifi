"""Execute packaged NSO under Unicorn with HIPC service doubles."""
import ctypes, hashlib, struct, zipfile
from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_INTR
from unicorn.arm64_const import (UC_ARM64_REG_X3 as X3, UC_ARM64_REG_X0 as X0, UC_ARM64_REG_X1 as X1,
    UC_ARM64_REG_PC as PC, UC_ARM64_REG_SP as SP, UC_ARM64_REG_TPIDRRO_EL0 as TLS)
def word(b,i=0):
    return struct.unpack_from('<I',b,i)[0]
def pack(*a):
    return struct.pack('<'+'I'*len(a),*a)
base,tls=0x400000,0x430000
folder='atmosphere/contents/4200000053574946/'
z=zipfile.ZipFile('sys-sleep-wifi.zip')
assert z.read(folder+'flags/boot2.flag')==b''
p=z.read(folder+'exefs.nsp')
assert p[:4]==b'PFS0' and word(p,4)==2
files={}
for i in (16,40):
    off,size,name=struct.unpack_from('<QQI',p,i)
    pos=64+word(p,8)+off
    files[p[64+name:].split(b'\0')[0]]=p[pos:pos+size]
meta=files[b'main.npdm']
assert meta[:4]==b'META' and b'nifm:s' in meta and b'psc:m' in meta
assert struct.unpack_from('<Q',meta,meta.index(b'ACI0')+16)[0]==int(folder.split('/')[-2],16)
nso=files[b'main']
assert nso[:4]==b'NSO0'
segments={}
lz=ctypes.CDLL('/opt/homebrew/lib/liblz4.dylib')
for i in range(3):
    off,dest,size=struct.unpack_from('<III',nso,16+i*16)
    buf=ctypes.create_string_buffer(size)
    assert lz.LZ4_decompress_safe(nso[off:],buf,word(nso,96+i*4),size)==size
    assert hashlib.sha256(buf.raw).digest()==nso[160+i*32:192+i*32]
    segments[base+dest]=buf.raw

def check(events, expected, enabled=True, fail=None, initial=None):
    log=initial
    m=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
    m.mem_map(base,0x40000)
    for addr,data in segments.items(): m.mem_write(addr,data)
    m.reg_write(TLS,tls)
    m.reg_write(SP,tls)
    m.reg_write(X1,111)
    writes,acks=[],[]
    queue=list(events)
    panel=0
    ms=0
    def interrupt(u,no,_):
        nonlocal enabled,fail,log,panel,ms
        svc=(word(u.mem_read(u.reg_read(PC)-4,4))>>5)&65535
        h=u.reg_read(X0)
        u.reg_write(X0,0)
        if svc==30:
            ms+=1
            u.reg_write(X0,ms*19200)
        elif svc==7 and fail=='register': u.emu_stop()
        elif svc==31: u.reg_write(X1,10)
        elif svc==24:
            if not queue: u.emu_stop()
            elif isinstance(queue[0],str):
                tick=queue.pop(0)
                assert u.reg_read(X3) in (250000000,1000000000)
                ms+=u.reg_read(X3)//1000000
                if tick=='external': enabled=True
                panel={'off':0,'on':1,'starting':2,'ending':3,'bad':-1,'external':0}[tick]
                u.reg_write(X0,0xea01)
            else: u.reg_write(X1,0)
        elif svc==33:
            b=bytes(u.mem_read(tls,256))
            if word(b)&65535==2: return
            if h in (12,14) and b[16]==2 and word(b)&65535==4: return
            pos=b.index(b'SFCI', 16)
            cmd=word(b,pos+8)
            domain=h in (11,12,14) and word(b)&65535==4
            handles=payload=b''
            err=0
            if cmd==3 and word(b)&65535==5: payload=pack(0)
            elif h==10:
                if cmd==1:
                    name=b[pos+16:pos+24].rstrip(b'\0')
                    handles=pack(32,{b'nifm:s':11,b'psc:m':12,b'fsp-srv':14,b'lbl':15,b'omm':16}[name])
                else: assert cmd==0
            elif h==15:
                assert cmd==8
                if panel<0: err=0x4321
                else: payload=pack(panel)
            elif h==16:
                assert cmd==0
                payload=pack(fail=='dock')
            elif not domain:
                assert cmd==0
                payload=pack(1)
            elif h==14:
                obj=word(b,pos-12)
                if obj==1:
                    if cmd==18:
                        if fail=='sd': err=0x402
                        else: payload=pack(2)
                    else: assert cmd==1
                elif obj==2:
                    assert bytes(u.mem_read(word(b,12),21)).split(bytes(1))[0]==b'/sys-sleep-wifi.log'
                    if cmd==8:
                        if log is None: err=0x202
                        else: payload=pack(3)
                    else:
                        assert cmd==0 and log is None
                        log=b''
                else:
                    assert obj==3
                    if cmd==4: payload=pack(len(log),0)
                    elif cmd==3: log=b''
                    else:
                        assert cmd==1
                        flush,off,size=struct.unpack_from('<QQQ',b,pos+16)
                        assert flush==1 and off==len(log) and size==word(b,8)
                        if fail=='full': err=0x402
                        else: log+=bytes(u.mem_read(word(b,12),size))
            elif h==11:
                if cmd==5: payload=pack(2)
                elif cmd==17:
                    payload=pack(enabled)
                    if fail=='read': err=1
                else:
                    assert cmd==16
                    value=b[pos+16]
                    if value: assert panel==1 and events[len(events)-len(queue)-2:len(events)-len(queue)]==['on','on']
                    writes.append(value)
                    if fail==value: err,fail=1,None
                    else: enabled=value
            else:
                assert h==12
                if cmd==0 and word(b,pos-12)==1: payload=pack(2)
                elif cmd==0:
                    assert word(b,pos+16)==126
                    if fail=='register': err=0x1234abcd
                    else: handles=pack(2,13)
                elif cmd==1: payload=pack(queue.pop(0),0)
                else:
                    assert cmd==4
                    acks.append(word(b,pos+16))
            reply=pack(0,16 | (1<<31 if handles else 0))+handles
            reply=reply.ljust(16,b'\0')+bytes(16 if domain else 0)
            u.mem_write(tls,reply+b'SFCO'+pack(0,err,0)+payload)
        else: assert svc in (22,23),svc
    m.hook_add(UC_HOOK_INTR,interrupt)
    m.emu_start(base,base+0x40000,count=30000000)
    assert not queue and writes==expected and acks==[s for s in events if isinstance(s,int)],(queue,writes,acks)
    print('PASS',len(events),'events',len(writes),'writes')
    return (log or b'').decode()

wake=[2,3,4,1,0]
lit=['on']*3
cycle=wake+['off']+lit
ok=' OK rc=0x00000000'
error=' ERROR rc=0x00000001'
normal=check(cycle,[0,1])
assert 'LIT confirmed wifi=on'+ok in normal and 'VERIFY wifi=off'+ok in normal
assert 'SNAPSHOT wifi=off'+ok in check(cycle,[],False)
check(wake+['off']*20,[0])
check(wake+['starting','on','off','ending','bad'],[0])
check(wake+['off']+wake+['off']+wake+lit,[0,1])
assert 'GUARD re-disable' in check(wake+['external','external']+lit,[0,0,0,1])
check(wake+['external']+lit,[0],False)
check([2,5],[0])
check(['on','off']+lit,[0,1])
check(['on','off']+lit,[],fail='dock')
check([0,1,2,2,0,0]+lit,[0,1])
assert 'GUARD read'+error in check(cycle,[],fail='read')
assert 'SLEEP disable'+error in check(cycle,[0,0,1],fail=0)
retry=check(cycle+['on'],[0,1,1],fail=1)
assert 'LIT restore-on'+error in retry and 'LIT restore-on'+ok in retry
assert check(cycle*100,[0,1]*100).count('LIT restore-on'+ok)==100
assert not check(cycle,[0,1],fail='full')
assert not check(cycle,[0,1],fail='sd')
assert check(cycle,[0,1],initial=b'old\n')=='old\n'+normal
assert check(cycle,[0,1],initial=b'x'*1048576)==normal
assert 'START register ERROR rc=0x1234ABCD' in check([],[],fail='register')
print(normal)
