! ftx_mtd - the multithreaded FT8 decoder of WSJT-X 3.0 (MTD, lib/ft8var: ft8_decodevar) for
! libftx.dll. A port of the FT8 "lmultift8" branch of lib/decoder.f90 (multimode_decoder,
! WSJT-X 3.0.2) with the defaults of widgets/mainwindow.cpp, without the GUI, the Fox / Hound
! modes and the files of jt9 (decoded.txt, houndcallers.txt).
!
! Changes against decoder.f90:
!  - the band nfa .. nfb is split into numthreads parts in ONE parallel region (the thread
!    number picks the part) instead of a block of "parallel sections" for each thread count
!    1 .. 12; the parts and the nthr argument of decodevar are the same;
!  - the decodes go to a callback (ftx_api), serialized here (critical ftx_mtd_emit);
!  - the callsign data base (ALLCALL7.TXT, read once by cwfilter) from share_dir, set by
!    the caller (the folder of the DLL).
! State is kept between the periods (as in WSJT-X): one decode at a time, from one thread.
module ftx_mtd
  use, intrinsic :: iso_c_binding
!$ use omp_lib
  use ft8_decodevar
  use ft8_mod1, only : ndecodes,allmessages,allsnrs,allfreq,mycall12_0,         &
       mycall12_00,hiscall12_0,nmsg,odd,even,oddcopy,evencopy,nlasttx,          &
       lqsomsgdcd,mycalllen1,msgroot,msgrootlen,lapmyc,sumxdtt,avexdt,          &
       nfawide,nfbwide,mycall,hiscall,lhound,mybcall,hisbcall,lenabledxcsearch, &
       lwidedxcsearch,hisgrid4,lmultinst,dd8,nft8cycles,lskiptx1,ncandallthr,   &
       nincallthr,incall,msgincall,xdtincall,maskincallthr,ltxing,hisgrid
  use packjt77, only : lcommonft8b
  use prog_args, only : share_dir
  implicit none
  private

  ! the decodes of one call: counted, their DT kept for the DT tracking (as decoder.f90)
  type, extends(ft8_decodervar) :: counting_decodervar
     integer :: decodedvar = 0
     real :: xdtt(200) = 0.
  end type counting_decodervar

  abstract interface
     subroutine mtd_emit(snr, dt, freq, decoded, nap, qual)
       integer, intent(in) :: snr, nap
       real, intent(in) :: dt, freq, qual
       character(len=37), intent(in) :: decoded
     end subroutine mtd_emit
  end interface

  procedure(mtd_emit), pointer, save :: g_emit => null()
  type(counting_decodervar), save :: dec
  logical, save :: first = .true., firstsd = .true.
  logical(1), save :: lhoundprev = .false.
  integer, save :: nintcount = 0

  public :: mtd_decode, mtd_threads, mtd_emit

contains

  ! the number of decoding threads, as WSJT-X: nuser 0 = auto (from the logical cores),
  ! 1 .. 12 = that many (not more than the cores)
  function mtd_threads(nuser) result(n)
    integer, intent(in) :: nuser
    integer :: n, numcores
    numcores = 1
!$  numcores = omp_get_num_procs()
    n = 1
    if(nuser == 0) then
       if(numcores == 1) then
          n = 1
       else if(numcores > 1 .and. numcores < 5) then
          n = numcores - 1
       else if(numcores > 4 .and. numcores < 9) then
          n = numcores - 2
       else if(numcores > 8 .and. numcores < 16) then
          n = numcores - 3
       else
          n = 12
       endif
    else if(nuser > 0 .and. nuser < 13) then
       n = min(nuser, numcores)
    endif
  end function mtd_threads

  ! the base callsign: the part of a compound call (prefix / suffix) that holds the call area
  function basecall(c) result(b)
    character(len=12), intent(in) :: c
    character(len=12) :: b
    integer :: i0, i, best, lbest, seg0
    b = c
    if(index(c, '/') == 0) return
    best = 1; lbest = 0; seg0 = 1
    do i = 1, len_trim(c) + 1
       if(i > len_trim(c) .or. c(i:i) == '/') then
          if(i - seg0 > lbest) then
             best = seg0
             lbest = i - seg0
          endif
          seg0 = i + 1
       endif
    end do
    i0 = best
    b = c(i0:i0 + lbest - 1)
  end function basecall

  subroutine onvar(this, snr, dt, freq, decodedvar, nap, qual)
    class(ft8_decodervar), intent(inout) :: this
    integer, intent(in) :: snr
    real, intent(in) :: dt
    real, intent(in) :: freq
    character(len=37), intent(in) :: decodedvar
    integer, intent(in) :: nap
    real, intent(in) :: qual
    character(len=37) :: d
!$omp critical(ftx_mtd_emit)
    d = decodedvar
    if(associated(g_emit)) call g_emit(snr, dt, freq, d, nap, qual)
    select type(this)
    type is (counting_decodervar)
       if(this%decodedvar < 200) then
          this%decodedvar = this%decodedvar + 1
          this%xdtt(this%decodedvar) = dt
       endif
    end select
!$omp end critical(ftx_mtd_emit)
  end subroutine onvar

  ! one FT8 period: dd (12000 S/s, 180000 samples; WSJT-X gives the MTD the audio up to
  ! nzhsym 49 = 169344 samples, zeros after), the band nfa .. nfb, the RX / TX audio
  ! frequencies, QSO progress, hhmmss of the period start, the threads (0 = auto),
  ! a priori decoding, the calls. Returns the number of decodes.
  function mtd_decode(dd, nfa_in, nfb_in, nfqso_in, nftx, nqso, nutc, nuserthr, lapon,       &
       mycall_in, hiscall_in, hisgrid_in, emit) result(nd)
    real, intent(in) :: dd(180000)
    integer, intent(in) :: nfa_in, nfb_in, nfqso_in, nftx, nqso, nutc, nuserthr
    logical, intent(in) :: lapon
    character(len=12), intent(in) :: mycall_in, hiscall_in
    character(len=6), intent(in) :: hisgrid_in
    procedure(mtd_emit) :: emit
    integer :: nd

    integer :: numthreads, nfa, nfb, nfqso, nsec, i, m, nindex, nFT8decd, nfdelta, it, fa, fb
    integer :: ncontest, napwid, ncandthin, ndtcenter, nft8rxfsens
    logical(1) :: lmycallstd, lhiscallstd, stophint, lft8lowth, lft8subpass, lhideft8dupes, lapon1
    logical :: std
    real :: sumxdt, dtmed, forcedt

    g_emit => emit
    dec%decodedvar = 0
    dec%xdtt = 0.
    ncandallthr = 0

    mycall = mycall_in
    hiscall = hiscall_in
    hisgrid = hisgrid_in
    hisgrid4 = hisgrid(1:4)
    mybcall = basecall(mycall)
    hisbcall = basecall(hiscall)
    call stdcall(mycall, std)
    lmycallstd = std
    call stdcall(hiscall, std)
    lhiscallstd = std .and. hiscall /= ' '

    ! the parameters of the MTD as mainwindow.cpp sets them (defaults; HF)
    ncontest = 0
    napwid = 5                   ! a priori decoding bandwidth below 30 MHz
    ncandthin = 100
    ndtcenter = 0
    nft8rxfsens = 3              ! RX frequency sensitivity: high
    nft8cycles = 3               ! decoding cycles
    stophint = .false.
    lft8lowth = .true.           ! FT8 sensitivity 3: low thresholds + subpass
    lft8subpass = .true.
    lhideft8dupes = .false.
    lapon1 = lapon

    ! the audio: up to nzhsym 49 (as WSJT-X: decoder start "Normal")
    dd8(1:49*3456) = dd(1:49*3456)
    dd8(49*3456+1:) = 0.

    lqsomsgdcd = .false.
    if(first) then
       call cwfilter(first)                ! + ALLCALL7.TXT to memory
       first = .false.
    endif
    lenabledxcsearch = hiscall /= ' '      ! WSJT-X: a DX call entered (and not auto-sequencing)
    lwidedxcsearch = .true.
    lmultinst = .false.
    lskiptx1 = .false.
    ltxing = .false.
    mycalllen1 = len_trim(mycall) + 1
    msgroot = ''
    msgroot = trim(mycall)//' '//trim(hiscall)//' '
    msgrootlen = len_trim(msgroot)
    lcommonft8b = .true.
    lhound = .false.
    forcedt = 0.

    if((hiscall /= hiscall12_0 .and. hiscall /= ' ') .or. (mycall /= mycall12_0 .and. mycall /= ' ') &
         .or. (lhound .neqv. lhoundprev)) then
       if(hiscall /= ' ') then
          call tone8(lmycallstd, lhiscallstd)
          hiscall12_0 = hiscall
          mycall12_0 = mycall
       endif
       lhoundprev = lhound
    endif
    if(lmycallstd .and. mycall /= ' ' .and. mycall12_00 /= mycall) then
       call tone8myc()
       mycall12_00 = mycall
    endif

    ndecodes = 0
    allmessages = ""
    allsnrs = 0
    allfreq = 0.
    numthreads = mtd_threads(nuserthr)
!$  call omp_set_dynamic(.false.)
!$  call omp_set_max_active_levels(2)

    nfa = nfa_in
    nfb = nfb_in
    nfqso = nfqso_in
    nfawide = nfa
    nfbwide = nfb

    nsec = mod(nutc, 100)
    nmsg = 0
    if(nsec /= 0 .and. nsec /= 15 .and. nsec /= 30 .and. nsec /= 45) then
       odd%lstate = .false.
       even%lstate = .false.
       oddcopy%lstate = .false.
       evencopy%lstate = .false.
    endif
    if(firstsd) then
       odd%lstate = .false.
       even%lstate = .false.
       firstsd = .false.
    endif
    if(nsec == 0 .or. nsec == 30) then
       evencopy%msg = even%msg
       evencopy%freq = even%freq
       evencopy%dt = even%dt
       evencopy%lstate = even%lstate
       even%lstate = .false.
    endif
    if(nsec == 15 .or. nsec == 45) then
       oddcopy%msg = odd%msg
       oddcopy%freq = odd%freq
       oddcopy%dt = odd%dt
       oddcopy%lstate = odd%lstate
       odd%lstate = .false.
    endif

    nlasttx = 0
    lapmyc = 0
    nFT8decd = 0
    sumxdt = 0.0
    call fillhashvar(numthreads, .false.)
    call ft8apsetvar(lmycallstd, lhiscallstd, numthreads)

    ! the band in numthreads parts (decoder.f90: nfdelta, nfmid1 .. nfmid11, the last part
    ! to nfb, nthr = the number of the part)
    nfdelta = nint(abs(nfb - nfa) / real(numthreads))
!$omp parallel num_threads(numthreads) default(shared) private(it, fa, fb) if(numthreads > 1)
    it = 0
!$  it = omp_get_thread_num()
    fa = nfa + it * nfdelta
    if(it > 0) fa = fa + 1
    fb = nfa + (it + 1) * nfdelta
    if(it == numthreads - 1) then
       fb = nfb
    else if(it == numthreads - 2 .and. fb + 1 > nfb) then
       fb = nfb - 1
    endif
    call dec%decodevar(onvar, nqso, nfqso, nft8rxfsens, nftx, nutc, fa, fb, ncandthin,       &
         ndtcenter, nsec, napwid, lmycallstd, lhiscallstd, stophint, it + 1, numthreads,       &
         .false., lft8lowth, lft8subpass, lhideft8dupes, lapon1, ncontest)
!$omp end parallel

    do i = 1, numthreads
       do m = 1, nincallthr(i)
          nindex = maskincallthr(i) + m
          incall(30:2:-1) = incall(30-1:1:-1)
          incall(1)%msg = msgincall(nindex)
          incall(1)%xdt = xdtincall(nindex)
       enddo
    enddo
    if(nsec == 0 .or. nsec == 30) even(nmsg+1:130)%lstate = .false.
    if(nsec == 15 .or. nsec == 45) odd(nmsg+1:130)%lstate = .false.

    ! the DT tracking of the decoder (avexdt: where it centres its search), as decoder.f90
    nFT8decd = dec%decodedvar
    dtmed = 0.
    if(nintcount > 0) nintcount = nintcount - 1
    if(nFT8decd == 0) then
       avexdt = forcedt
    else
       if(nFT8decd > 2) then
          do i = 1, nFT8decd
             if(i < nFT8decd - 1) then
                if((dec%xdtt(i) > dec%xdtt(i+1) .and. dec%xdtt(i) < dec%xdtt(i+2)) .or.         &
                     (dec%xdtt(i) < dec%xdtt(i+1) .and. dec%xdtt(i) > dec%xdtt(i+2))) then
                   dtmed = dec%xdtt(i)
                else if((dec%xdtt(i+1) > dec%xdtt(i) .and. dec%xdtt(i+1) < dec%xdtt(i+2)) .or.  &
                     (dec%xdtt(i+1) < dec%xdtt(i) .and. dec%xdtt(i+1) > dec%xdtt(i+2))) then
                   dtmed = dec%xdtt(i+1)
                else if((dec%xdtt(i+2) > dec%xdtt(i) .and. dec%xdtt(i+2) < dec%xdtt(i+1)) .or.  &
                     (dec%xdtt(i+2) < dec%xdtt(i) .and. dec%xdtt(i+2) > dec%xdtt(i+1))) then
                   dtmed = dec%xdtt(i+2)
                else
                   dtmed = dec%xdtt(i)
                endif
                sumxdt = sumxdt + dtmed
             else
                sumxdt = sumxdt + dtmed
             endif
          enddo
          if(nFT8decd > 5) then
             avexdt = (avexdt + sumxdt / nFT8decd) / 2
          else if(nFT8decd == 5) then
             avexdt = (1.1 * avexdt + 0.9 * sumxdt / nFT8decd) / 2
          else if(nFT8decd == 4) then
             avexdt = (1.25 * avexdt + 0.75 * sumxdt / nFT8decd) / 2
          else if(nFT8decd == 3) then
             avexdt = (1.35 * avexdt + 0.65 * sumxdt / nFT8decd) / 2
          endif
       else if(nFT8decd > 0) then
          sumxdt = sum(dec%xdtt(1:nFT8decd))
          if(nFT8decd == 2) then
             avexdt = (1.5 * avexdt + 0.5 * sumxdt / nFT8decd) / 2
          else if(nFT8decd == 1) then
             avexdt = (1.75 * avexdt + 0.25 * sumxdt) / 2
          endif
       endif
    endif
    if(nFT8decd > 10 .and. nintcount == 1) avexdt = sumxdt / nFT8decd
    call fillhashvar(numthreads, .true.)
    if(nFT8decd == 0) avexdt = 0.
    nd = nFT8decd
    g_emit => null()
  end function mtd_decode

end module ftx_mtd
