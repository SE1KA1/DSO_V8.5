# -*- coding: utf-8 -*-
"""Generate Lab25_USB_HID.uvprojx for Keil uVision 5."""
import os

# Paths relative to MDK-ARM/
APP_SRC = [
    ('main.c', r'..\App\main.c'),
    ('usbh_conf.c', r'..\App\usbh_conf.c'),
]

COMMON_SRC = [
    ('bsp_led.c', r'..\..\Common\Src\bsp_led.c'),
    ('bsp_i2c_soft.c', r'..\..\Common\Src\bsp_i2c_soft.c'),
    ('mcp23017.c', r'..\..\Common\Src\mcp23017.c'),
    ('bsp_uart.c', r'..\..\Common\Src\bsp_uart.c'),
    ('bsp_delay.c', r'..\..\Common\Src\bsp_delay.c'),
    ('exp_clock.c', r'..\..\Common\Src\exp_clock.c'),
    ('exp_board.c', r'..\..\Common\Src\exp_board.c'),
    ('xo2_modea.c', r'..\..\Common\Src\xo2_modea.c'),
    ('exp_it.c', r'..\..\Common\Src\exp_it.c'),
    # exp_syscalls.c is GCC/newlib only; Keil uses fputc in bsp_uart.c
]

HAL_SRC = [
    'stm32h7xx_hal.c',
    'stm32h7xx_hal_cortex.c',
    'stm32h7xx_hal_rcc.c',
    'stm32h7xx_hal_rcc_ex.c',
    'stm32h7xx_hal_gpio.c',
    'stm32h7xx_hal_uart.c',
    'stm32h7xx_hal_uart_ex.c',
    'stm32h7xx_hal_usart.c',
    'stm32h7xx_hal_tim.c',
    'stm32h7xx_hal_tim_ex.c',
    'stm32h7xx_hal_dma.c',
    'stm32h7xx_hal_pwr.c',
    'stm32h7xx_hal_pwr_ex.c',
    'stm32h7xx_hal_flash.c',
    'stm32h7xx_hal_flash_ex.c',
    'stm32h7xx_hal_adc.c',
    'stm32h7xx_hal_adc_ex.c',
    'stm32h7xx_hal_qspi.c',
    'stm32h7xx_hal_spi.c',
    'stm32h7xx_hal_sd.c',
    'stm32h7xx_hal_rtc.c',
    'stm32h7xx_hal_rtc_ex.c',
    'stm32h7xx_hal_sd_ex.c',
    'stm32h7xx_ll_sdmmc.c',
    'stm32h7xx_hal_sram.c',
    'stm32h7xx_hal_sdram.c',
    'stm32h7xx_hal_ltdc.c',
    'stm32h7xx_ll_fmc.c',
    'stm32h7xx_hal_mdma.c',
    'stm32h7xx_hal_hcd.c',
    'stm32h7xx_ll_usb.c',
]

# USB Host library (core + HID class)
USBH_SRC = [
    ('usbh_core.c', r'..\..\..\Libraries\STM32_USB_Host_Library\Core\Src\usbh_core.c'),
    ('usbh_ctlreq.c', r'..\..\..\Libraries\STM32_USB_Host_Library\Core\Src\usbh_ctlreq.c'),
    ('usbh_ioreq.c', r'..\..\..\Libraries\STM32_USB_Host_Library\Core\Src\usbh_ioreq.c'),
    ('usbh_pipes.c', r'..\..\..\Libraries\STM32_USB_Host_Library\Core\Src\usbh_pipes.c'),
    ('usbh_hid.c', r'..\..\..\Libraries\STM32_USB_Host_Library\Class\HID\Src\usbh_hid.c'),
    ('usbh_hid_keybd.c', r'..\..\..\Libraries\STM32_USB_Host_Library\Class\HID\Src\usbh_hid_keybd.c'),
    ('usbh_hid_mouse.c', r'..\..\..\Libraries\STM32_USB_Host_Library\Class\HID\Src\usbh_hid_mouse.c'),
    ('usbh_hid_parser.c', r'..\..\..\Libraries\STM32_USB_Host_Library\Class\HID\Src\usbh_hid_parser.c'),
]

CMSIS_SRC = [
    ('system_stm32h7xx.c', r'..\..\..\Libraries\CMSIS\Device\ST\STM32H7xx\Source\Templates\system_stm32h7xx.c'),
    ('startup_stm32h743xx.s', r'..\..\..\Libraries\CMSIS\Device\ST\STM32H7xx\Source\Templates\arm\startup_stm32h743xx.s'),
]

# Include paths (relative to MDK-ARM/)
INC_PATHS = [
    r'..\App',
    r'..\..\Common\Inc',
    r'..\..\..\Libraries\STM32H7xx_HAL_Driver\Inc',
    r'..\..\..\Libraries\CMSIS\Include',
    r'..\..\..\Libraries\CMSIS\Device\ST\STM32H7xx\Include',
    r'..\..\..\Libraries\STM32_USB_Host_Library\Core\Inc',
    r'..\..\..\Libraries\STM32_USB_Host_Library\Class\HID\Inc',
]

DEFINES = 'USE_HAL_DRIVER,STM32H743xx'


def file_entry(name, path, ftype=1):
    """Create a File XML entry.
    FileType: 1 = C source, 2 = ASM source, 5 = header
    """
    return f'''            <File>
              <FileName>{name}</FileName>
              <FileType>{ftype}</FileType>
              <FilePath>{path}</FilePath>
            </File>'''


def group_entry(group_name, files):
    files_xml = '\n'.join(files)
    return f'''        <Group>
          <GroupName>{group_name}</GroupName>
          <Files>
{files_xml}
          </Files>
        </Group>'''


def main():
    # Build file groups
    app_files = [file_entry(name, path, 1) for name, path in APP_SRC]
    common_files = [file_entry(name, path, 1) for name, path in COMMON_SRC]
    hal_files = [file_entry(f, r'..\..\..\Libraries\STM32H7xx_HAL_Driver\Src\\' + f, 1) for f in HAL_SRC]
    cmsis_files = []
    for name, path in CMSIS_SRC:
        ftype = 2 if name.endswith('.s') else 1
        cmsis_files.append(file_entry(name, path, ftype))

    usbh_files = [file_entry(name, path, 1)
                  for name, path in USBH_SRC]
    groups = [
        group_entry('App', app_files),
        group_entry('Common', common_files),
        group_entry('HAL_Driver', hal_files),
        group_entry('USB_Host', usbh_files),
        group_entry('CMSIS', cmsis_files),
    ]

    groups_xml = '\n'.join(groups)
    inc_path_str = ';'.join(INC_PATHS)

    uvprojx = f'''<?xml version="1.0" encoding="UTF-8" standalone="no" ?>
<Project xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" xsi:noNamespaceSchemaLocation="project_projx.xsd">

  <SchemaVersion>2.1</SchemaVersion>

  <Header>### uVision Project, (C) Keil Software</Header>

  <Targets>
    <Target>
      <TargetName>Flash</TargetName>
      <ToolsetNumber>0x4</ToolsetNumber>
      <ToolsetName>ARM-ADS</ToolsetName>
      <pCCUsed>6240000::V6.24::ARMCLANG</pCCUsed>
      <uAC6>1</uAC6>
      <TargetOption>
        <TargetCommonOption>
          <Device>STM32H743IITx</Device>
          <Vendor>STMicroelectronics</Vendor>
          <PackID>Keil.STM32H7xx_DFP.4.1.3</PackID>
          <PackURL>https://www.keil.com/pack/</PackURL>
          <Cpu>IRAM(0x20000000,0x00020000) IRAM2(0x24000000,0x00080000) IROM(0x08000000,0x00100000) IROM2(0x08100000,0x00100000) XRAM(0x30000000,0x00048000) XRAM2(0x38000000,0x00010000) CPUTYPE("Cortex-M7") FPU3(DFPU) DSP CLOCK(25000000) ELITTLE</Cpu>
          <FlashUtilSpec></FlashUtilSpec>
          <StartupFile></StartupFile>
          <FlashDriverDll>UL2CM3(-S0 -C0 -P0 -FD20000000 -FC8000 -FN1 -FF0STM32H7x_2048 -FS08000000 -FL0200000 -FP0($$Device:STM32H743IITx$CMSIS\\Flash\\STM32H7x_2048.FLM))</FlashDriverDll>
          <DeviceId>0</DeviceId>
          <RegisterFile></RegisterFile>
          <MemoryEnv></MemoryEnv>
          <Cmp></Cmp>
          <Asm></Asm>
          <Linker></Linker>
          <OHString></OHString>
          <InfinionOptionDll></InfinionOptionDll>
          <SLE66CMisc></SLE66CMisc>
          <SLE66AMisc></SLE66AMisc>
          <SLE66LinkerMisc></SLE66LinkerMisc>
          <SFDFile>$$Device:STM32H743IITx$CMSIS\\SVD\\STM32H743.svd</SFDFile>
          <bCustSvd>0</bCustSvd>
          <UseEnv>0</UseEnv>
          <BinPath></BinPath>
          <IncludePath></IncludePath>
          <LibPath></LibPath>
          <RegisterFilePath></RegisterFilePath>
          <DBRegisterFilePath></DBRegisterFilePath>
          <TargetStatus>
            <Error>0</Error>
            <ExitCodeStop>0</ExitCodeStop>
            <ButtonStop>0</ButtonStop>
            <NotGenerated>0</NotGenerated>
            <InvalidFlash>1</InvalidFlash>
          </TargetStatus>
          <OutputDirectory>.\\Objects\\</OutputDirectory>
          <OutputName>Lab25_USB_HID</OutputName>
          <CreateExecutable>1</CreateExecutable>
          <CreateLib>0</CreateLib>
          <CreateHexFile>1</CreateHexFile>
          <DebugInformation>1</DebugInformation>
          <BrowseInformation>0</BrowseInformation>
          <ListingPath>.\\Listings\\</ListingPath>
          <HexFormatSelection>1</HexFormatSelection>
          <Merge32K>0</Merge32K>
          <CreateBatchFile>0</CreateBatchFile>
          <BeforeCompile>
            <RunUserProg1>0</RunUserProg1>
            <RunUserProg2>0</RunUserProg2>
            <UserProg1Name></UserProg1Name>
            <UserProg2Name></UserProg2Name>
            <UserProg1Dos16Mode>0</UserProg1Dos16Mode>
            <UserProg2Dos16Mode>0</UserProg2Dos16Mode>
            <nStopU1X>0</nStopU1X>
            <nStopU2X>0</nStopU2X>
          </BeforeCompile>
          <BeforeMake>
            <RunUserProg1>0</RunUserProg1>
            <RunUserProg2>0</RunUserProg2>
            <UserProg1Name></UserProg1Name>
            <UserProg2Name></UserProg2Name>
            <UserProg1Dos16Mode>0</UserProg1Dos16Mode>
            <UserProg2Dos16Mode>0</UserProg2Dos16Mode>
            <nStopB1X>0</nStopB1X>
            <nStopB2X>0</nStopB2X>
          </BeforeMake>
          <AfterMake>
            <RunUserProg1>0</RunUserProg1>
            <RunUserProg2>0</RunUserProg2>
            <UserProg1Name></UserProg1Name>
            <UserProg2Name></UserProg2Name>
            <UserProg1Dos16Mode>0</UserProg1Dos16Mode>
            <UserProg2Dos16Mode>0</UserProg2Dos16Mode>
            <nStopA1X>0</nStopA1X>
            <nStopA2X>0</nStopA2X>
          </AfterMake>
          <SelectedForBatchBuild>0</SelectedForBatchBuild>
          <SVCSIdString></SVCSIdString>
        </TargetCommonOption>
        <CommonProperty>
          <UseCPPCompiler>0</UseCPPCompiler>
          <RVCTCodeConst>0</RVCTCodeConst>
          <RVCTZI>0</RVCTZI>
          <RVCTOtherData>0</RVCTOtherData>
          <ModuleSelection>0</ModuleSelection>
          <IncludeInBuild>1</IncludeInBuild>
          <AlwaysBuild>0</AlwaysBuild>
          <GenerateAssemblyFile>0</GenerateAssemblyFile>
          <AssembleAssemblyFile>0</AssembleAssemblyFile>
          <PublicsOnly>0</PublicsOnly>
          <StopOnExitCode>3</StopOnExitCode>
          <CustomArgument></CustomArgument>
          <IncludeLibraryModules></IncludeLibraryModules>
          <ComprImg>1</ComprImg>
        </CommonProperty>
        <DllOption>
          <SimDllName>SARMCM3.DLL</SimDllName>
          <SimDllArguments> -REMAP -MPU</SimDllArguments>
          <SimDlgDll>DCM.DLL</SimDlgDll>
          <SimDlgDllArguments>-pCM7</SimDlgDllArguments>
          <TargetDllName>SARMCM3.DLL</TargetDllName>
          <TargetDllArguments> -MPU</TargetDllArguments>
          <TargetDlgDll>TCM.DLL</TargetDlgDll>
          <TargetDlgDllArguments>-pCM7</TargetDlgDllArguments>
        </DllOption>
        <DebugOption>
          <OPTHX>
            <HexSelection>1</HexSelection>
            <HexRangeLowAddress>0</HexRangeLowAddress>
            <HexRangeHighAddress>0</HexRangeHighAddress>
            <HexOffset>0</HexOffset>
            <Oh166RecLen>16</Oh166RecLen>
          </OPTHX>
        </DebugOption>
        <Utilities>
          <Flash1>
            <UseTargetDll>1</UseTargetDll>
            <UseExternalTool>0</UseExternalTool>
            <RunIndependent>0</RunIndependent>
            <UpdateFlashBeforeDebugging>1</UpdateFlashBeforeDebugging>
            <Capability>1</Capability>
            <DriverSelection>4100</DriverSelection>
          </Flash1>
          <bUseTDR>1</bUseTDR>
          <Flash2>BIN\\UL2CM3.DLL</Flash2>
          <Flash3>"" ()</Flash3>
          <Flash4></Flash4>
          <pFcarmOut></pFcarmOut>
          <pFcarmGrp></pFcarmGrp>
          <pFcArmRoot></pFcArmRoot>
          <FcArmLst>0</FcArmLst>
        </Utilities>
        <TargetArmAds>
          <ArmAdsMisc>
            <GenerateListings>0</GenerateListings>
            <asHll>1</asHll>
            <asAsm>1</asAsm>
            <asMacX>1</asMacX>
            <asSyms>1</asSyms>
            <asFals>1</asFals>
            <asDbgD>1</asDbgD>
            <asForm>1</asForm>
            <ldLst>0</ldLst>
            <ldmm>1</ldmm>
            <ldXref>1</ldXref>
            <BigEnd>0</BigEnd>
            <AdsALst>1</AdsALst>
            <AdsACrf>1</AdsACrf>
            <AdsANop>0</AdsANop>
            <AdsANot>0</AdsANot>
            <AdsLLst>1</AdsLLst>
            <AdsLmap>1</AdsLmap>
            <AdsLcgr>1</AdsLcgr>
            <AdsLsym>1</AdsLsym>
            <AdsLszi>1</AdsLszi>
            <AdsLtoi>1</AdsLtoi>
            <AdsLsun>1</AdsLsun>
            <AdsLven>1</AdsLven>
            <AdsLsxf>1</AdsLsxf>
            <RvctClst>0</RvctClst>
            <GenPPlst>0</GenPPlst>
            <AdsCpuType>"Cortex-M7"</AdsCpuType>
            <RvctDeviceName></RvctDeviceName>
            <mOS>0</mOS>
            <uocRom>0</uocRom>
            <uocRam>0</uocRam>
            <hadIROM>1</hadIROM>
            <hadIRAM>1</hadIRAM>
            <hadXRAM>1</hadXRAM>
            <uocXRam>0</uocXRam>
            <RvdsVP>3</RvdsVP>
            <RvdsMve>0</RvdsMve>
            <RvdsCdeCp>0</RvdsCdeCp>
            <nBranchProt>0</nBranchProt>
            <hadIRAM2>1</hadIRAM2>
            <hadIROM2>1</hadIROM2>
            <StupSel>8</StupSel>
            <useUlib>0</useUlib>
            <EndSel>0</EndSel>
            <uLtcg>0</uLtcg>
            <nSecure>0</nSecure>
            <RoSelD>3</RoSelD>
            <RwSelD>4</RwSelD>
            <CodeSel>0</CodeSel>
            <OptFeed>0</OptFeed>
            <NoZi1>0</NoZi1>
            <NoZi2>0</NoZi2>
            <NoZi3>0</NoZi3>
            <NoZi4>0</NoZi4>
            <NoZi5>0</NoZi5>
            <Ro1Chk>0</Ro1Chk>
            <Ro2Chk>0</Ro2Chk>
            <Ro3Chk>0</Ro3Chk>
            <Ir1Chk>1</Ir1Chk>
            <Ir2Chk>1</Ir2Chk>
            <Ra1Chk>0</Ra1Chk>
            <Ra2Chk>0</Ra2Chk>
            <Ra3Chk>0</Ra3Chk>
            <Im1Chk>0</Im1Chk>
            <Im2Chk>1</Im2Chk>
            <OnChipMemories>
              <Ocm1>
                <Type>0</Type>
                <StartAddress>0x0</StartAddress>
                <Size>0x0</Size>
              </Ocm1>
              <Ocm2>
                <Type>0</Type>
                <StartAddress>0x0</StartAddress>
                <Size>0x0</Size>
              </Ocm2>
              <Ocm3>
                <Type>0</Type>
                <StartAddress>0x0</StartAddress>
                <Size>0x0</Size>
              </Ocm3>
              <Ocm4>
                <Type>0</Type>
                <StartAddress>0x0</StartAddress>
                <Size>0x0</Size>
              </Ocm4>
              <Ocm5>
                <Type>0</Type>
                <StartAddress>0x0</StartAddress>
                <Size>0x0</Size>
              </Ocm5>
              <Ocm6>
                <Type>0</Type>
                <StartAddress>0x0</StartAddress>
                <Size>0x0</Size>
              </Ocm6>
              <IRAM>
                <Type>0</Type>
                <StartAddress>0x20000000</StartAddress>
                <Size>0x20000</Size>
              </IRAM>
              <IROM>
                <Type>1</Type>
                <StartAddress>0x8000000</StartAddress>
                <Size>0x100000</Size>
              </IROM>
              <XRAM>
                <Type>1</Type>
                <StartAddress>0x30000000</StartAddress>
                <Size>0x48000</Size>
              </XRAM>
              <OCR_RVCT1>
                <Type>1</Type>
                <StartAddress>0x0</StartAddress>
                <Size>0x0</Size>
              </OCR_RVCT1>
              <OCR_RVCT2>
                <Type>1</Type>
                <StartAddress>0x0</StartAddress>
                <Size>0x0</Size>
              </OCR_RVCT2>
              <OCR_RVCT3>
                <Type>1</Type>
                <StartAddress>0x0</StartAddress>
                <Size>0x0</Size>
              </OCR_RVCT3>
              <OCR_RVCT4>
                <Type>1</Type>
                <StartAddress>0x8000000</StartAddress>
                <Size>0x100000</Size>
              </OCR_RVCT4>
              <OCR_RVCT5>
                <Type>1</Type>
                <StartAddress>0x8100000</StartAddress>
                <Size>0x100000</Size>
              </OCR_RVCT5>
              <OCR_RVCT6>
                <Type>0</Type>
                <StartAddress>0x30000000</StartAddress>
                <Size>0x48000</Size>
              </OCR_RVCT6>
              <OCR_RVCT7>
                <Type>0</Type>
                <StartAddress>0x38000000</StartAddress>
                <Size>0x10000</Size>
              </OCR_RVCT7>
              <OCR_RVCT8>
                <Type>0</Type>
                <StartAddress>0x0</StartAddress>
                <Size>0x0</Size>
              </OCR_RVCT8>
              <OCR_RVCT9>
                <Type>0</Type>
                <StartAddress>0x20000000</StartAddress>
                <Size>0x20000</Size>
              </OCR_RVCT9>
              <OCR_RVCT10>
                <Type>0</Type>
                <StartAddress>0x24000000</StartAddress>
                <Size>0x80000</Size>
              </OCR_RVCT10>
            </OnChipMemories>
            <RvctStartVector></RvctStartVector>
          </ArmAdsMisc>
          <Cads>
            <interw>1</interw>
            <Optim>1</Optim>
            <oTime>0</oTime>
            <SplitLS>0</SplitLS>
            <OneElfS>1</OneElfS>
            <Strict>0</Strict>
            <EnumInt>0</EnumInt>
            <PlainCh>0</PlainCh>
            <Ropi>0</Ropi>
            <Rwpi>0</Rwpi>
            <wLevel>2</wLevel>
            <uThumb>0</uThumb>
            <uSurpInc>0</uSurpInc>
            <uC99>1</uC99>
            <uGnu>0</uGnu>
            <useXO>0</useXO>
            <v6Lang>6</v6Lang>
            <v6LangP>1</v6LangP>
            <vShortEn>1</vShortEn>
            <vShortWch>1</vShortWch>
            <v6Lto>0</v6Lto>
            <v6WtE>0</v6WtE>
            <v6Rtti>0</v6Rtti>
            <VariousControls>
              <MiscControls></MiscControls>
              <Define>{DEFINES}</Define>
              <Undefine></Undefine>
              <IncludePath>{inc_path_str}</IncludePath>
            </VariousControls>
          </Cads>
          <Aads>
            <interw>1</interw>
            <Ropi>0</Ropi>
            <Rwpi>0</Rwpi>
            <thumb>0</thumb>
            <SplitLS>0</SplitLS>
            <SwStkChk>0</SwStkChk>
            <NoWarn>0</NoWarn>
            <uSurpInc>0</uSurpInc>
            <useXO>0</useXO>
            <ClangAsOpt>4</ClangAsOpt>
            <VariousControls>
              <MiscControls></MiscControls>
              <Define></Define>
              <Undefine></Undefine>
              <IncludePath></IncludePath>
            </VariousControls>
          </Aads>
          <LDads>
            <umfTarg>0</umfTarg>
            <Ropi>0</Ropi>
            <Rwpi>0</Rwpi>
            <noStLib>0</noStLib>
            <RepFail>1</RepFail>
            <useFile>0</useFile>
            <TextAddressRange>0x08000000</TextAddressRange>
            <DataAddressRange>0x20000000</DataAddressRange>
            <pXoBase></pXoBase>
            <ScatterFile></ScatterFile>
            <IncludeLibs></IncludeLibs>
            <IncludeLibsPath></IncludeLibsPath>
            <Misc>--remove</Misc>
            <LinkerInputFile></LinkerInputFile>
            <DisabledWarnings></DisabledWarnings>
          </LDads>
        </TargetArmAds>
      </TargetOption>
      <Groups>
{groups_xml}
      </Groups>
    </Target>
  </Targets>
</Project>
'''

    out_path = os.path.join(os.path.dirname(__file__), 'Lab25_USB_HID.uvprojx')
    with open(out_path, 'w', encoding='utf-8') as f:
        f.write(uvprojx)
    print(f'Generated: {out_path}')


if __name__ == '__main__':
    main()
