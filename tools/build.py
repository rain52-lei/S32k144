from pathlib import Path
import argparse
import hashlib
import os
import subprocess
import sys

root=Path(__file__).resolve().parents[1]
parser=argparse.ArgumentParser()
parser.add_argument('--variant',choices=['boot','app_a','app_b','all'],default='all')
args=parser.parse_args()
arm=Path(os.environ.get('S32K_GCC','G:/S32D/S32DS/build_tools/gcc_v6.3/gcc-6.3-arm32-eabi/bin/arm-none-eabi-gcc.exe'))
runtime=arm.parent.parent/'arm-none-eabi/newlib'
env=os.environ.copy()
env['PATH']=str(arm.parent)+os.pathsep+env.get('PATH','')
env['TMP']=env['TEMP']=str(root/'build')
env['PYTHONDONTWRITEBYTECODE']='1'
def run(command):
    result=subprocess.run([str(x) for x in command],env=env,capture_output=True,text=True,encoding='utf-8',errors='replace')
    if result.returncode:
        print(result.stdout+result.stderr,flush=True)
        raise SystemExit(result.returncode)
    if result.stdout.strip():print(result.stdout.strip(),flush=True)

include=['include','Generated_Code','SDK/platform/drivers/src/clock/S32K1xx','SDK/platform/devices',
         'SDK/platform/devices/common','SDK/platform/devices/S32K144/include','SDK/platform/devices/S32K144/startup',
         'SDK/platform/drivers/inc','SDK/platform/drivers/src/ftm','SDK/platform/drivers/src/lpuart',
         'SDK/platform/drivers/src/flash','SDK/rtos/osif','SDK/platform/pal/inc']
sources=[]
for folder in ['src','Generated_Code','Sources','SDK']:sources+=sorted((root/folder).rglob('*.c'))
sources+=[root/'Project_Settings/Startup_Code/startup_S32K144.S']
headers=[]
for folder in ['include','Generated_Code','SDK']:headers+=sorted((root/folder).rglob('*.h'))
header_digest=hashlib.sha256(b''.join(p.read_bytes() for p in headers)).hexdigest()
common=['-std=c99','-Wall','-Wextra','-Werror','-pedantic','-Os','-g','-mcpu=cortex-m4','-mthumb',
        '-mfloat-abi=hard','-mfpu=fpv4-sp-d16','-ffunction-sections','-fdata-sections','-fno-common',
        '-DCPU_S32K144HFT0VLLT','-DCPU_S32K144','-DTURN_ON_CPU0','-DSTART_FROM_FLASH',
        '--sysroot='+str(runtime)]+['-I'+str(root/p) for p in include]
for variant in (['boot','app_a','app_b'] if args.variant=='all' else [args.variant]):
    out=root/'build'/variant;out.mkdir(parents=True,exist_ok=True)
    flags=common+(['-DBCM_BOOT=1','-DBCM_APP_BASE=0U'] if variant=='boot' else ['-DBCM_APP_BASE='+('0x10000U' if variant=='app_a' else '0x44000U')])
    signature=hashlib.sha256((header_digest+repr(flags)).encode()).hexdigest()
    previous=(out/'compile_signature.txt').read_text() if (out/'compile_signature.txt').exists() else ''
    objects=[]
    print('Building '+variant,flush=True)
    for source in sources:
        target=out/(str(source.relative_to(root))+'.o');target.parent.mkdir(parents=True,exist_ok=True)
        if signature!=previous or not target.exists() or target.stat().st_mtime<source.stat().st_mtime:
            run([arm]+flags+['-c',source,'-o',target])
        objects.append(target)
    elf=out/('bcm_'+variant+'.elf')
    link=['-mcpu=cortex-m4','-mthumb','-mfloat-abi=hard','-mfpu=fpv4-sp-d16','--sysroot='+str(runtime),
          '-specs=nano.specs','-specs=nosys.specs','-Wl,--gc-sections','-Wl,-Map,'+str(out/'firmware.map'),'-n',
          '-T',str(root/'Project_Settings/Linker_Files'/(variant+'.ld'))]
    run([arm]+link+objects+['-o',elf])
    run([arm.parent/'arm-none-eabi-size.exe',elf])
    for fmt,suffix in [('binary','.bin'),('ihex','.hex')]:run([arm.parent/'arm-none-eabi-objcopy.exe','-O',fmt,elf,elf.with_suffix(suffix)])
    (out/'compile_signature.txt').write_text(signature)
    print('Built '+str(elf),flush=True)
