// sp_hook.inc - SallyPort oracle command for Altirra 4.40 (harness only).
//
// tools/altirra_build.py copies this file into the Altirra source tree and
// includes it in src/Altirra/source/debuggerautotest.cpp. It is compiled only
// into the Altirra test oracle. It never goes into SallyPort or an output.
//
// Debugger command (registered with the /autotest switch):
//   .sp_run <record> <out> <frames> [<dumpdir> <first> <last>]
// Numbers in the Altirra debugger are hexadecimal.
//
// The command makes a cold reset with zeroed RAM, a locked random seed and
// no acceleration (fast boot, floating-point and SIO patches off). It applies
// the SallyPort input record (harness/sp_common.h format) at line 0, cycle 0
// of each frame, as the core does. For each raw GTIA frame it writes 240
// FNV-1a 32-bit row hashes over the TC-03 window: core frame buffer columns
// 24-359 (hpos $2C-$D3), which are raw frame columns 88-423. It can also
// write the window of some frames as PGM files.
//
// Output <out>: one text line "SPALT1 <frames stored> <frame ticks> <status>",
// then the row hashes (little-endian uint32).
// SP_TRACE="<first> <last>" (environment): writes the CPU history of frame
// ticks first..last to <out>.trace, one instruction on each line.
//
// SP_XEX=<xex file> and SP_XEX_TABLE=<segment table> (environment, v0.3
// P7): the XEX loader trap of the SallyPort ports (runtime/sp_xex.c) in
// Altirra. sp_rows --xex FILE --seg-out FILE writes the table. CPU hooks at
// DSKINV ($E453) and at the INIT return ($E000) run after the interrupt
// checks and before the opcode fetch, with no bus cycles and no change to
// memory, as the trap of the core does. The bytes go through the CPU write
// path: RAM, the device of an I/O page, or no effect on a ROM page.

#include "pia.h"
#include "gtia.h"
#include "cpu.h"
#include "antic.h"
#include "cpuhookmanager.h"
#include <at/atcore/scheduler.h>
#include <at/atcpu/history.h>

namespace {
	struct SPRecEvent {
		uint32 frame;
		uint8 stick, trig, consol;
	};

	struct SPXexSeg {
		uint16 start, end;	// end included
		uint32 offset;		// offset of the first data byte in the file
	};

	// The XEX loader trap of runtime/sp_xex.c (states and addresses).
	class SPXexTrap {
	public:
		enum { kOff, kBoot, kInit, kDone };
		static constexpr uint16 kTrapBoot = 0xE453;
		static constexpr uint16 kTrapInit = 0xE000;

		vdfastvector<uint8> mImage;
		vdfastvector<SPXexSeg> mSegs;
		int mState = kOff;
		size_t mNext = 0;
		bool mbRunSet = false;
		ATCPUHookNode *mpHookBoot = nullptr;
		ATCPUHookNode *mpHookInit = nullptr;

		bool Load(const char *xexPath, const char *tablePath, VDStringA& err);
		void Install();
		void Remove();
		uint8 OnHook(uint16 pc);

	private:
		static bool Covers(const SPXexSeg& s, uint32 a) { return a >= s.start && a <= s.end; }
		static uint16 Word(uint16 a) { return (uint16)(g_sim.DebugReadByte(a) | (g_sim.DebugReadByte((uint16)(a + 1)) << 8)); }
		static void Push(uint8 v) {
			ATCPUEmulator& cpu = g_sim.GetCPU();
			uint8 s = cpu.GetS();
			g_sim.GetCPUMemory().WriteByte((uint16)(0x100 | s), v);
			cpu.SetS((uint8)(s - 1));
		}
	};

	bool SPXexTrap::Load(const char *xexPath, const char *tablePath, VDStringA& err) {
		FILE *f = fopen(xexPath, "rb");
		if (!f) {
			err = "xex-open";
			return false;
		}
		uint8 buf[65536];
		size_t n;
		while((n = fread(buf, 1, sizeof buf, f)) > 0)
			mImage.insert(mImage.end(), buf, buf + n);
		fclose(f);

		f = fopen(tablePath, "r");
		if (!f) {
			err = "xex-table-open";
			return false;
		}
		char line[128];
		while(fgets(line, sizeof line, f)) {
			unsigned s, e;
			unsigned long off;
			if (sscanf(line, "%x %x %lu", &s, &e, &off) != 3)
				continue;
			if (s > e || e > 0xFFFF || off + (e - s) >= mImage.size()) {
				fclose(f);
				err = "xex-table-bad";
				return false;
			}
			mSegs.push_back(SPXexSeg { (uint16)s, (uint16)e, (uint32)off });
		}
		fclose(f);
		if (mSegs.empty()) {
			err = "xex-table-empty";
			return false;
		}
		mState = kBoot;
		return true;
	}

	void SPXexTrap::Install() {
		ATCPUHookManager& hm = *g_sim.GetCPU().GetHookManager();
		mpHookBoot = hm.AddHook(kATCPUHookMode_Always, kTrapBoot, 0, [this](uint16 pc) { return OnHook(pc); });
		mpHookInit = hm.AddHook(kATCPUHookMode_Always, kTrapInit, 0, [this](uint16 pc) { return OnHook(pc); });
	}

	void SPXexTrap::Remove() {
		ATCPUHookManager& hm = *g_sim.GetCPU().GetHookManager();
		if (mpHookBoot) {
			hm.RemoveHook(mpHookBoot);
			mpHookBoot = nullptr;
		}
		if (mpHookInit) {
			hm.RemoveHook(mpHookInit);
			mpHookInit = nullptr;
		}
	}

	// Returns 0x4C (the PC changed: the CPU checks again at the new PC) when
	// the trap applies, else 0 (the instruction runs).
	uint8 SPXexTrap::OnHook(uint16 pc) {
		if (!((mState == kBoot && pc == kTrapBoot) || (mState == kInit && pc == kTrapInit)))
			return 0;

		ATCPUEmulator& cpu = g_sim.GetCPU();
		ATCPUEmulatorMemory& mem = g_sim.GetCPUMemory();

		if (mState == kBoot) {
			// The state after a disk boot that worked (sp_xex.c): BOOT? = 1,
			// COLDST = 0, DOSINI = the first RTS byte of the OS ROM.
			uint16 rts = 0;
			for(uint32 a = 0xD800; a < 0x10000; ++a) {
				if (g_sim.DebugReadByte((uint16)a) == 0x60) {
					rts = (uint16)a;
					break;
				}
			}
			mem.WriteByte(0x09, 0x01);
			mem.WriteByte(0x244, 0x00);
			mem.WriteByte(0x0C, (uint8)(rts & 0xFF));
			mem.WriteByte(0x0D, (uint8)(rts >> 8));
		}

		while(mNext < mSegs.size()) {
			const SPXexSeg& s = mSegs[mNext++];
			for(uint32 a = s.start; a <= s.end; ++a)
				mem.WriteByte((uint16)a, mImage[s.offset + (a - s.start)]);
			if (Covers(s, 0x2E0) || Covers(s, 0x2E1))
				mbRunSet = true;
			if (Covers(s, 0x2E2) || Covers(s, 0x2E3)) {
				Push((uint8)((kTrapInit - 1) >> 8));
				Push((uint8)((kTrapInit - 1) & 0xFF));
				mState = kInit;
				cpu.SetPC(Word(0x2E2));
				return 0x4C;
			}
		}

		mState = kDone;
		cpu.SetPC(mbRunSet ? Word(0x2E0) : mSegs[0].start);
		return 0x4C;
	}

	class ATDebuggerActiveCmdSPRun final : public vdrefcounted<IATDebuggerActiveCommand>, public IATSchedulerCallback {
	public:
		vdfastvector<SPRecEvent> mEvents;
		VDStringA mOutPath, mDumpDir;
		uint32 mFrames = 0, mDumpFirst = 1, mDumpLast = 0;

		bool IsBusy() const override { return true; }
		const char *GetPrompt() override { return ""; }
		void BeginCommand(IATDebugger *debugger) override;
		void EndCommand() override;
		bool ProcessSubCommand(const char *s) override { return !mbDone; }
		void OnScheduledEvent(uint32 id) override;

	private:
		void ApplyInput(uint32 f);
		void OnFrameTick();
		void OnRawFrame(const VDPixmap& px);
		void Trace();
		void Finish(const char *err);

		IATDebugger *mpDebugger = nullptr;
		ATGTIARawFrameFn mRawFrameFn;
		ATEvent *mpLineZeroEvent = nullptr;
		uint32 mEventId = 0;
		int mPiaInput = -1;
		uint32 mTicks = 0;			// frame ticks since the cold reset
		uint32 mStored = 0;			// raw frames written
		uint32 mTraceFirst = 1, mTraceLast = 0, mTraceBase = 0;
		bool mbDone = false;
		vdfastvector<uint32> mHashes;
		SPXexTrap mXex;
	};

	void ATDebuggerActiveCmdSPRun::BeginCommand(IATDebugger *debugger) {
		mpDebugger = debugger;
		mHashes.reserve((size_t)mFrames * 240);

		if (const char *tr = getenv("SP_TRACE")) {
			unsigned a = 0, b = 0;
			if (sscanf(tr, "%u %u", &a, &b) == 2) {
				mTraceFirst = a;
				mTraceLast = b;
			}
		}

		ATGTIAEmulator& gtia = g_sim.GetGTIA();
		gtia.SetArtifactingMode(ATArtifactMode::None);
		gtia.SetBlendModeEnabled(false);
		gtia.SetScanlinesEnabled(false);
		gtia.SetInterlaceEnabled(false);
		gtia.SetOverscanMode(ATGTIAEmulator::kOverscanFull);
		// PAL (v0.5): raw frame row y is scan line y, as on NTSC (src/Altirra/
		// source/gtia.cpp: the extended PAL overscan moves the rows).
		gtia.SetOverscanPALExtended(false);

		// Every frame must reach the raw frame callback.
		g_sim.SetFrameSkipEnabled(false);
		g_sim.SetTurboModeEnabled(false);

		// No acceleration: the OS and the game run as on hardware.
		g_sim.SetFastBootEnabled(false);
		g_sim.SetFPPatchEnabled(false);
		g_sim.SetSIOPatchEnabled(false);
		g_sim.SetDiskSIOPatchEnabled(false);
		g_sim.SetCassetteSIOPatchEnabled(false);
		g_sim.SetDeviceSIOPatchEnabled(false);
		g_sim.SetDeviceCIOBurstTransfersEnabled(false);

		// A disk title (v0.5, FR-13a): the SIO patch of the disk drive,
		// as the SIO service of the ports (runtime/sp_sio.c, ARCHITECTURE
		// section 12 settings parity). The same settings as /siopatch.
		const char *sioPatch = getenv("SP_SIOPATCH");
		if (sioPatch && sioPatch[0] == '1') {
			g_sim.SetSIOPatchEnabled(true);
			g_sim.SetDiskSIOPatchEnabled(true);
			g_sim.SetDiskSIOOverrideDetectEnabled(false);
		}

		// The same power-on state as the core: zeroed RAM, no random values.
		g_sim.SetMemoryClearMode(kATMemoryClearMode_Zero);
		g_sim.SetLockedRandomSeed(1);

		mPiaInput = g_sim.GetPIA().AllocInput();
		const char *xexPath = getenv("SP_XEX");
		const char *xexTable = getenv("SP_XEX_TABLE");
		if (xexPath && *xexPath) {
			VDStringA err;
			if (!xexTable || !mXex.Load(xexPath, xexTable, err)) {
				Finish(err.empty() ? "xex-table-missing" : err.c_str());
				return;
			}
			mXex.Install();
		}

		g_sim.ColdReset();
		ApplyInput(0);

		mRawFrameFn = [this](const VDPixmap& px) { OnRawFrame(px); };
		gtia.AddRawFrameCallback(&mRawFrameFn);
		mEventId = g_sim.GetEventManager()->AddEventCallback(kATSimEvent_FrameTick, [this] { OnFrameTick(); });
		mpDebugger->Run(kATDebugSrcMode_Same);
	}

	void ATDebuggerActiveCmdSPRun::EndCommand() {
		mXex.Remove();
		g_sim.GetScheduler()->UnsetEvent(mpLineZeroEvent);
		g_sim.GetGTIA().RemoveRawFrameCallback(&mRawFrameFn);
		g_sim.GetEventManager()->RemoveEventCallback(mEventId);
		g_sim.GetPIA().FreeInput(mPiaInput);
	}

	void ATDebuggerActiveCmdSPRun::ApplyInput(uint32 f) {
		uint8 stick = 0, trig = 0, consol = 0;
		for(const SPRecEvent& e : mEvents) {
			if (e.frame > f)
				break;
			stick = e.stick;
			trig = e.trig;
			consol = e.consol;
		}

		// PIA inputs are active low: a 0 bit pulls the line low.
		g_sim.GetPIA().SetInput(mPiaInput, UINT32_C(0x3FFFF) & ~(uint32)(stick & 0x0F));
		g_sim.GetGTIA().SetControllerTrigger(0, trig != 0);
		g_sim.GetGTIA().SetConsoleSwitch(0x07, false);
		if (consol & 7)
			g_sim.GetGTIA().SetConsoleSwitch(consol & 7, true);
	}

	// The frame tick comes at the start of vertical blank. The input changes
	// at line 0, cycle 0 of the next frame, where the core applies it.
	void ATDebuggerActiveCmdSPRun::OnFrameTick() {
		if (mbDone)
			return;

		++mTicks;
		Trace();

		ATAnticEmulator& antic = g_sim.GetAntic();
		const uint32 lines = antic.GetScanlineCount();
		const uint32 y = antic.GetBeamY();
		const uint32 x = antic.GetBeamX();
		g_sim.GetScheduler()->SetEvent((lines - y) * 114 - x, this, 1, mpLineZeroEvent);
	}

	// At line 0 of core frame n, Altirra has stored n raw frames (its raw
	// frame index is the core frame index + 1).
	void ATDebuggerActiveCmdSPRun::OnScheduledEvent(uint32 id) {
		mpLineZeroEvent = nullptr;
		if (!mbDone)
			ApplyInput(mStored);
	}

	void ATDebuggerActiveCmdSPRun::Trace() {
		ATCPUEmulator& cpu = g_sim.GetCPU();

		if (mTicks == mTraceFirst) {
			cpu.SetHistoryEnabled(true);
			mTraceBase = cpu.GetHistoryCounter();
		} else if (mTicks == mTraceLast + 1 && cpu.IsHistoryEnabled()) {
			uint32 n = cpu.GetHistoryCounter() - mTraceBase;
			if (n > (uint32)cpu.GetHistoryLength())
				n = (uint32)cpu.GetHistoryLength();

			VDStringA path(mOutPath);
			path += ".trace";
			if (FILE *f = fopen(path.c_str(), "w")) {
				for(uint32 i = n; i-- > 0; ) {
					const ATCPUHistoryEntry& he = cpu.GetHistory(i);
					fprintf(f, "%u %04X %02X %02X %02X %02X%s%s\n", he.mCycle, he.mPC, he.mA, he.mX, he.mY, he.mP,
						he.mbNMI ? " NMI" : "", he.mbIRQ ? " IRQ" : "");
				}
				fclose(f);
			}

			cpu.SetHistoryEnabled(false);
		}
	}

	void ATDebuggerActiveCmdSPRun::OnRawFrame(const VDPixmap& px) {
		if (mbDone)
			return;

		if (px.format != nsVDPixmap::kPixFormat_Pal8) {
			Finish("raw-frame-not-pal8");
			return;
		}

		// Raw frame column c is hpos c/2. Core column c is hpos $20 + c/2.
		const uint8 *base = (const uint8 *)px.data;
		for(uint32 y = 0; y < 240; ++y) {
			const uint8 *row = base + px.pitch * (ptrdiff_t)y + 64 + 24;
			uint32 h = 0x811C9DC5u;
			for(uint32 x = 0; x < 336; ++x) {
				h ^= row[x];
				h *= 0x01000193u;
			}
			mHashes.push_back(h);
		}

		if (!mDumpDir.empty() && mStored >= mDumpFirst && mStored <= mDumpLast) {
			VDStringA path;
			path.sprintf("%s/alt_%06u.pgm", mDumpDir.c_str(), mStored);
			if (FILE *f = fopen(path.c_str(), "wb")) {
				fprintf(f, "P5 384 240 255\n");
				for(uint32 y = 0; y < 240; ++y)
					fwrite(base + px.pitch * (ptrdiff_t)y + 64, 1, 384, f);
				fclose(f);
			}
		}

		if (++mStored >= mFrames)
			Finish(nullptr);
	}

	void ATDebuggerActiveCmdSPRun::Finish(const char *err) {
		mbDone = true;

		if (FILE *f = fopen(mOutPath.c_str(), "wb")) {
			fprintf(f, "SPALT1 %u %u %s\n", mStored, mTicks, err ? err : "ok");
			fwrite(mHashes.data(), sizeof(uint32), mHashes.size(), f);
			fclose(f);
		}

		mpDebugger->Stop();
		ATUIExit(true);
	}
}

void ATDebuggerCmdSPRun(ATDebuggerCmdParser& parser) {
	ATDebuggerCmdString recPath(true);
	ATDebuggerCmdString outPath(true);
	ATDebuggerCmdExprNum frames(true);
	ATDebuggerCmdString dumpDir(false);
	ATDebuggerCmdExprNum dumpFirst(false);
	ATDebuggerCmdExprNum dumpLast(false);
	parser >> recPath >> outPath >> frames >> dumpDir >> dumpFirst >> dumpLast >> 0;

	vdrefptr<ATDebuggerActiveCmdSPRun> cmd(new ATDebuggerActiveCmdSPRun);

	FILE *f = fopen(recPath->c_str(), "r");
	if (!f)
		throw MyError("Cannot open record: %s", recPath->c_str());

	// The same format as sp_rec_load: "frame stick0 trig0 consol", stick0
	// and consol in hexadecimal.
	char line[256];
	while(fgets(line, sizeof line, f)) {
		if (line[0] == '#')
			continue;
		unsigned fr, st, tr, co;
		if (sscanf(line, "%u %x %u %x", &fr, &st, &tr, &co) == 4)
			cmd->mEvents.push_back(SPRecEvent { fr, (uint8)st, (uint8)tr, (uint8)co });
	}
	fclose(f);

	cmd->mOutPath = *outPath;
	cmd->mFrames = (uint32)frames.GetValue();
	if (dumpDir.IsValid() && dumpFirst.IsValid() && dumpLast.IsValid()) {
		cmd->mDumpDir = *dumpDir;
		cmd->mDumpFirst = (uint32)dumpFirst.GetValue();
		cmd->mDumpLast = (uint32)dumpLast.GetValue();
	}

	ATGetDebugger()->StartActiveCommand(cmd);
}
