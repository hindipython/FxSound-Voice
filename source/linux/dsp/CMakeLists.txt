# FxSound for Linux - original DfxDsp engine as static lib "fxdsp" + C API (fxdsp.h). AGPL-3.0.
cmake_minimum_required(VERSION 3.16)
project(fxdsp C CXX)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
enable_testing()

get_filename_component(TOP ${CMAKE_CURRENT_SOURCE_DIR}/../.. ABSOLUTE)
set(DSP ${TOP}/dsp)
set(AP ${TOP}/audiopassthru)
set(ROOTS ${DSP}/ptutil/include ${DSP}/include ${AP}/include)

# Only what dfxpUniversalModifySamples and the DfxDspPrivate setters reach.
set(ENGINE_SRC
  ptutil/dfxp/dfxpComm.cpp ptutil/dfxp/dfxpEq.cpp ptutil/dfxp/dfxpGet.cpp ptutil/dfxp/dfxpInit.cpp
  ptutil/dfxp/dfxpProcess.cpp ptutil/dfxp/dfxpProcessClear.cpp ptutil/dfxp/dfxpProcessInt.cpp
  ptutil/dfxp/dfxpProcessReal.cpp ptutil/dfxp/dfxpQnt.cpp ptutil/dfxp/dfxpQuit.cpp
  ptutil/dfxp/dfxpRegistryStandard.cpp ptutil/dfxp/dfxpSession.cpp ptutil/dfxp/dfxpSet.cpp
  ptutil/dfxp/dfxpSpectrum.cpp ptutil/dfxp/dfxpUniversal.cpp
  ptutil/COM/Com.cpp ptutil/COM/ComMem.cpp ptutil/COM/Comget.cpp ptutil/COM/Comread.cpp
  ptutil/COM/Comwave.cpp ptutil/COM/Comwrite.cpp
  ptComSftDfx/Comsftwr.c ptComSftDfx/ComsftwrCPP.cpp
  ptechDsp/Play/Play16/Play16.c ptechDsp/Peq/Peq8/peq8p.c ptechDsp/Maximizer/Maxi16/Maxi16.c
  ptechDsp/Dly8/Dly8p.c ptechDsp/Lex/Lex16/Lex16.c ptechDsp/Aural/Aural0/Auralp.c ptechDsp/wide/Wide16/Wide16.c
  ptechDsp/Aural/Aural032/Auralp32.c ptechDsp/Dly32/Dly832/dly8p32.c ptechDsp/Lex/Lex32/Lex32.c
  ptechDsp/Maximizer/Maxi32/Maxi32.c ptechDsp/Peq/Peq832/peq8p32.c ptechDsp/Play/Play32/Play32.c
  ptechDsp/wide/Wide32/Wide32.c
  ptutil/Qnt/Qnt.cpp ptutil/Qnt/Qnt2But.cpp ptutil/Qnt/QntitoBoostCut.cpp ptutil/Qnt/Qntitol.cpp
  ptutil/Qnt/Qntitor.cpp ptutil/Qnt/Qntitor2.cpp ptutil/Qnt/Qntrtoi.cpp ptutil/Qnt/Qntrtol.cpp ptutil/Qnt/Qntrtor.cpp
  ptutil/Filt/Fil12But.cpp ptutil/Filt/FiltCalcBiqd.cpp ptutil/Filt/FiltCalcFilterResponse.cpp
  ptutil/Filt/FiltRun.cpp ptutil/Filt/FiltbiqdSos.cpp ptutil/Filt/Filtpoly.cpp
  ptutil/SOS/Sos.cpp ptutil/SOS/SosGet.cpp ptutil/SOS/SosProcess.cpp ptutil/SOS/SosSet.cpp
  ptutil/DspUtil/GraphicEq/GraphicEqGet.cpp ptutil/DspUtil/GraphicEq/GraphicEqInit.cpp
  ptutil/DspUtil/GraphicEq/GraphicEqInitBands.cpp ptutil/DspUtil/GraphicEq/GraphicEqInitSections.cpp
  ptutil/DspUtil/GraphicEq/GraphicEqProcess.cpp ptutil/DspUtil/GraphicEq/GraphicEqSet.cpp
  ptutil/DspUtil/SurroundSyn/SurroundSynInit.cpp ptutil/DspUtil/SurroundSyn/SurroundSynProcess.cpp
  ptutil/DspUtil/BinauralSync/BinauralSynGet.cpp ptutil/DspUtil/BinauralSync/BinauralSynInit.cpp
  ptutil/DspUtil/BinauralSync/BinauralSynProcess.cpp ptutil/DspUtil/BinauralSync/BinauralSynSet.cpp
  ptutil/DspUtil/spectrum/spectrumGet.cpp ptutil/DspUtil/spectrum/spectrumInit.cpp
  ptutil/DspUtil/spectrum/spectrumMessageValues.cpp ptutil/DspUtil/spectrum/spectrumProcess.cpp
  ptutil/DspUtil/spectrum/spectrumReset.cpp ptutil/DspUtil/spectrum/spectrumSet.cpp
  ptutil/dfxSharedUtil/dfxSharedUtil.cpp
  ptutil/realSample/realSampleForceLegalValues.cpp
)
list(TRANSFORM ENGINE_SRC PREPEND ${DSP}/)
list(APPEND ENGINE_SRC ${AP}/src/MTH/MthUtil.cpp ${AP}/src/MTH/MthBuffer.cpp ${AP}/src/MTH/Mthfreq.cpp)

# Windows is case-insensitive, the sources are not consistent ("c_Play.h" vs c_play.h).
# Make a symlink for every mis-cased quoted include: next to the includer's dir if the
# target lives there, else in one common dir for the include roots.
set(CI ${CMAKE_CURRENT_BINARY_DIR}/ci)
function(ci_lookup dir name out)
  file(GLOB cand ${dir}/*)
  string(TOLOWER "${name}" lname)
  foreach(c ${cand})
    get_filename_component(n ${c} NAME)
    string(TOLOWER "${n}" ln)
    if(ln STREQUAL lname)
      set(${out} ${c} PARENT_SCOPE)
      return()
    endif()
  endforeach()
  set(${out} "" PARENT_SCOPE)
endfunction()
set(SCAN ${ENGINE_SRC})
foreach(r ${ROOTS})
  file(GLOB hs ${r}/*.h)
  list(APPEND SCAN ${hs})
endforeach()
foreach(s ${ENGINE_SRC})
  get_filename_component(d ${s} DIRECTORY)
  file(GLOB hs ${d}/*.h ${d}/*.H)
  list(APPEND SCAN ${hs})
endforeach()
list(REMOVE_DUPLICATES SCAN)
foreach(f ${SCAN})
  get_filename_component(dir ${f} DIRECTORY)
  file(STRINGS ${f} incs REGEX "^[ \t]*#[ \t]*include[ \t]*\"")
  foreach(line ${incs})
    string(REGEX REPLACE ".*\"([^\"]+)\".*" "\\1" name "${line}")
    if(name MATCHES "[/\\]" OR EXISTS ${dir}/${name})
      continue()
    endif()
    set(hit "")
    foreach(r ${ROOTS})
      if(EXISTS ${r}/${name})
        set(hit 1)
      endif()
    endforeach()
    if(hit)
      continue()
    endif()
    ci_lookup(${dir} ${name} real)
    if(real)
      string(MD5 h ${dir})
      set(dst ${CI}/${h})
    else()
      set(dst ${CI}/common)
      foreach(r ${ROOTS})
        if(NOT real)
          ci_lookup(${r} ${name} real)
        endif()
      endforeach()
    endif()
    if(real AND NOT EXISTS ${dst}/${name})
      file(MAKE_DIRECTORY ${dst})
      file(CREATE_LINK ${real} ${dst}/${name} SYMBOLIC)
    endif()
  endforeach()
endforeach()
foreach(s ${ENGINE_SRC})
  get_filename_component(d ${s} DIRECTORY)
  string(MD5 h ${d})
  if(EXISTS ${CI}/${h})
    set_source_files_properties(${s} PROPERTIES INCLUDE_DIRECTORIES ${CI}/${h})
  endif()
endforeach()

add_library(fxdsp STATIC ${ENGINE_SRC} compat/compat.cpp fxdsp.cpp ${DSP}/voice/voice.c)
target_include_directories(fxdsp
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../include
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/compat)
# SYSTEM: the engine headers' own warnings must not drown ours.
target_include_directories(fxdsp SYSTEM PRIVATE ${ROOTS} ${CI}/common ${DSP}/ptutil/dfxp)
target_compile_definitions(fxdsp PRIVATE WIN32 NDEBUG _LIB PT_NON_MFC DSPSOFT_TARGET PT_DSP_BUILD=PT_DSP_DFX)
# Engine type-puns float/long freely: no strict aliasing. Its own warnings are not ours to fix.
target_compile_options(fxdsp PRIVATE -fno-strict-aliasing -include ${CMAKE_CURRENT_SOURCE_DIR}/compat/pt_prelude.h)
set_source_files_properties(${ENGINE_SRC} PROPERTIES COMPILE_OPTIONS "-w")
set_source_files_properties(compat/compat.cpp fxdsp.cpp ${DSP}/voice/voice.c PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra")
target_link_libraries(fxdsp PUBLIC m)

add_executable(test_fxdsp test_fxdsp.c)
target_compile_options(test_fxdsp PRIVATE -Wall -Wextra)
target_link_libraries(test_fxdsp fxdsp)
add_test(NAME fxdsp COMMAND test_fxdsp)

add_executable(test_voice ${DSP}/voice/test_voice.c)
target_compile_options(test_voice PRIVATE -Wall -Wextra)
target_link_libraries(test_voice fxdsp)
add_test(NAME voice COMMAND test_voice)
