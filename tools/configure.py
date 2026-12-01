from pathlib import Path
import re
import xml.etree.ElementTree as ET
root=Path(__file__).resolve().parents[1]
original=(root/'tools/linker_template.ld').read_text(encoding='utf-8')
folder=root/'Project_Settings/Linker_Files'
for name,base,length in [('boot',0,0x10000),('app_a',0x10000,0x34000),('app_b',0x44000,0x34000)]:
    text=original.replace('ORIGIN = 0x00000000, LENGTH = 0x00000400',f'ORIGIN = 0x{base:08X}, LENGTH = 0x00000400')
    text=text.replace('ORIGIN = 0x00000400, LENGTH = 0x00000010',f'ORIGIN = 0x{base+0x400:08X}, LENGTH = 0x00000010')
    text=text.replace('ORIGIN = 0x00000410, LENGTH = 0x0007FBF0',f'ORIGIN = 0x{base+0x410:08X}, LENGTH = 0x{length-0x410:08X}')
    text=text.replace('LENGTH = 0x00007000','LENGTH = 0x00006F00')
    text=text.replace('  ASSERT(__StackLimit',f'  ASSERT(__CODE_END <= 0x{base+length:08X}, "firmware exceeds reserved image slot")\n  ASSERT(__StackLimit')
    (folder/f'{name}.ld').write_text(text,encoding='utf-8')
(folder/'S32K144_64_flash.ld').write_text((folder/'app_a.ld').read_text(encoding='utf-8'),encoding='utf-8')
path=root/'Generated_Code/flexTimer_pwm1.c'
text=path.read_text(encoding='utf-8')
start=text.index('ftm_independent_ch_param_t flexTimer_pwm1_IndependentChannelsConfig[')
end=text.index('/* PWM configuration',start)
channels='ftm_independent_ch_param_t flexTimer_pwm1_IndependentChannelsConfig[4] = {\n'
for i in range(4): channels+=f'    {{{i}U, FTM_POLARITY_LOW, 0U, false, FTM_LOW_STATE, false, FTM_MAIN_DUPLICATED, false}},\n'
channels+='};\n\n'
text=text[:start]+channels+text[end:]
text=text.replace('1U, /* Number of independent PWM channels */','4U, /* Number of independent PWM channels */')
path.write_text(text,encoding='utf-8')
path=root/'Generated_Code/flexTimer_pwm1.h'
text=path.read_text(encoding='utf-8')
text=re.sub(r'IndependentChannelsConfig\[\d+\]', 'IndependentChannelsConfig[4]', text)
path.write_text(text,encoding='utf-8')
path=root/'Generated_Code/can_pal1.c'
text=path.read_text(encoding='utf-8').replace('CAN_LOOPBACK_MODE','CAN_NORMAL_MODE')
path.write_text(text,encoding='utf-8')
print('Configured four LED PWM channels and isolated boot/A/B linker layouts')
path=root/'.cproject'
document=ET.parse(path)
for tool in document.iter('tool'):
    if tool.get('name') == 'Standard S32DS C Compiler':
        for option in tool.findall('option'):
            if option.get('valueType') == 'includePath':
                present={node.get('value') for node in option}
                for name in ['lpuart','flash']:
                    value='"${ProjDirPath}/SDK/platform/drivers/src/'+name+'"'
                    if value not in present:
                        ET.SubElement(option,'listOptionValue',{'builtIn':'false','value':value})
ET.indent(document,space='    ')
document.write(path,encoding='utf-8',xml_declaration=True)
