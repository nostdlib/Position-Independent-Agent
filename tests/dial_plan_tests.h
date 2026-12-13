#pragma once

#include "lib/runtime.h"
#include "tests.h"

// =============================================================================
// Dial Plan Tests — how a listener NAME becomes a connection
//
// Hermetic: every sequence runs over recording fakes, with no socket and no resolver, so it
// means the same on every target. The transport behind one attempt is exercised by the
// WebSocket tests against real servers.
// =============================================================================

class DialPlanTests
{
private:
	static constexpr USIZE MaxAttempts = 16;

	// One recorded attempt
	struct Attempt
	{
		IPAddress Address;
		BOOL IsEdge;
	};

	// The scripted world of one test: which addresses accept, what the resolver answers,
	// and what was dialled, in order
	struct Script
	{
		const IPAddress *Accepting; // Addresses whose dial succeeds
		USIZE AcceptingCount;
		BOOL EdgesAnswer; // A failing edge attempt is an ANSWER (not an upgrade), not a silent failure
		const IPAddress *Silent; // The one address that fails without answering, whatever EdgesAnswer says
		BOOL ResolverFails;
		DialBudget *ExpireDuringDial; // The clock to run out inside the next dial
		UINT32 ResolverCalls;
		Attempt Log[MaxAttempts];
		USIZE LogCount;

		BOOL Accepts(const IPAddress &address) const
		{
			for (USIZE i = 0; i < AcceptingCount; i++)
			{
				if (Accepting[i] == address)
					return true;
			}
			return false;
		}

		VOID Record(const IPAddress &address, BOOL isEdge)
		{
			if (LogCount < MaxAttempts)
			{
				Log[LogCount].Address = address;
				Log[LogCount].IsEdge = isEdge;
			}
			LogCount++;
		}

		BOOL Logged(USIZE index, const IPAddress &address, BOOL isEdge) const
		{
			return index < LogCount && Log[index].Address == address && Log[index].IsEdge == isEdge;
		}
	};

	// The dialler the plan calls: records every address, accepts the scripted ones. A failing
	// edge attempt reports an answer the way the real dialler does when the edge answered
	// without an upgrade (the count on the trace), and stays silent otherwise.
	static auto Dialler(Script &script)
	{
		return [&script](const CHAR *, const IPAddress &address, BOOL isEdge, DialTrace *trace) -> Result<INT32, Error>
		{
			script.Record(address, isEdge);
			if (script.ExpireDuringDial)
			{
				script.ExpireDuringDial->DeadlineNs = 1; // Long past
				script.ExpireDuringDial = nullptr;
			}
			if (script.Accepts(address))
				return Result<INT32, Error>::Ok((INT32)script.LogCount);
			if (isEdge && trace && script.EdgesAnswer && (script.Silent == nullptr || !(*script.Silent == address)))
				trace->EdgeAnswers++;
			return Result<INT32, Error>::Err(Error::Ws_CreateFailed);
		};
	}

	// The resolver the plan calls: counts its calls, answers the scripted address or fails
	static auto Resolver(Script &script, const IPAddress &answer)
	{
		return [&script, &answer](const CHAR *) -> Result<IPAddress, Error>
		{
			script.ResolverCalls++;
			if (script.ResolverFails)
				return Result<IPAddress, Error>::Err(Error::Dns_ResolveFailed);
			return Result<IPAddress, Error>::Ok(answer);
		};
	}

	// Byte i of an address integer, counting from the first octet
	static UINT32 Octet(UINT32 address, USIZE index)
	{
		return (address >> (8 * (UINT32)index)) & 0xFF;
	}

	static BOOL HasOctets(UINT32 address, UINT32 a, UINT32 b, UINT32 c, UINT32 d)
	{
		return Octet(address, 0) == a && Octet(address, 1) == b && Octet(address, 2) == c && Octet(address, 3) == d;
	}

	// Every edge answers without an upgrade: the resolver is asked once, after all of them,
	// and its answer is dialled
	static BOOL TestEdgesThenResolver()
	{
		IPAddress edges[EdgeAddressCount];
		GetEdgeAddresses(edges, EdgeAddressCount);
		IPAddress answer = IPAddress::FromIPv4(0x01010101);

		Script script{};
		script.Accepting = &answer;
		script.AcceptingCount = 1;
		script.EdgesAnswer = true;
		DialMemory memory;
		DialTrace trace;

		auto result = DialEdgesThenResolve("listener.example", edges, EdgeAddressCount, &memory, nullptr, &trace, Dialler(script), Resolver(script, answer));

		BOOL ok = result.IsOk();
		ok = ok && script.LogCount == EdgeAddressCount + 1;
		for (USIZE i = 0; i < EdgeAddressCount; i++)
			ok = ok && script.Logged(i, edges[i], true);
		ok = ok && script.Logged(EdgeAddressCount, answer, false);
		ok = ok && script.ResolverCalls == 1;
		ok = ok && trace.EdgeAttempts == EdgeAddressCount && trace.EdgeAnswers == EdgeAddressCount && trace.Resolved;
		ok = ok && !memory.HasGoodEdge && memory.EdgesRefused;

		if (!ok)
			LOG_ERROR("Edges-then-resolver: log %u entries, resolver %u calls, edge attempts %u", (UINT32)script.LogCount, script.ResolverCalls, trace.EdgeAttempts);
		return ok;
	}

	// An edge accepts: nothing after it is tried and the resolver is never asked; the edge
	// is remembered and is the only address of the next dial
	static BOOL TestEdgeAccepted()
	{
		IPAddress edges[EdgeAddressCount];
		GetEdgeAddresses(edges, EdgeAddressCount);
		const IPAddress *third = &edges[2];
		DialMemory memory;
		DialTrace trace;

		Script first{};
		first.Accepting = third;
		first.AcceptingCount = 1;
		auto result = DialEdgesThenResolve("listener.example", edges, EdgeAddressCount, &memory, nullptr, &trace, Dialler(first), Resolver(first, edges[0]));

		BOOL ok = result.IsOk();
		ok = ok && first.LogCount == 3 && first.Logged(0, edges[0], true) && first.Logged(1, edges[1], true) && first.Logged(2, edges[2], true);
		ok = ok && first.ResolverCalls == 0 && !trace.Resolved && trace.EdgeAttempts == 3;
		ok = ok && memory.HasGoodEdge && memory.GoodEdge == edges[2] && !memory.EdgesRefused;

		// Next dial: the remembered edge alone
		Script second{};
		second.Accepting = third;
		second.AcceptingCount = 1;
		result = DialEdgesThenResolve("listener.example", edges, EdgeAddressCount, &memory, nullptr, &trace, Dialler(second), Resolver(second, edges[0]));
		ok = ok && result.IsOk() && second.LogCount == 1 && second.Logged(0, edges[2], true) && second.ResolverCalls == 0;

		if (!ok)
			LOG_ERROR("Edge accepted: first log %u entries / %u resolver calls, second log %u entries", (UINT32)first.LogCount, first.ResolverCalls, (UINT32)second.LogCount);
		return ok;
	}

	// The remembered edge starts to refuse: it is dropped, every edge gets its turn again,
	// then the resolver is asked
	static BOOL TestRememberedEdgeRefuses()
	{
		IPAddress edges[EdgeAddressCount];
		GetEdgeAddresses(edges, EdgeAddressCount);
		IPAddress answer = IPAddress::FromIPv4(0x01010101);
		DialMemory memory;
		memory.HasGoodEdge = true;
		memory.GoodEdge = edges[2];
		DialTrace trace;

		Script script{};
		script.Accepting = &answer;
		script.AcceptingCount = 1;
		script.EdgesAnswer = true;
		auto result = DialEdgesThenResolve("listener.example", edges, EdgeAddressCount, &memory, nullptr, &trace, Dialler(script), Resolver(script, answer));

		BOOL ok = result.IsOk();
		ok = ok && script.LogCount == EdgeAddressCount + 2 && script.Logged(0, edges[2], true);
		for (USIZE i = 0; i < EdgeAddressCount; i++)
			ok = ok && script.Logged(i + 1, edges[i], true);
		ok = ok && script.ResolverCalls == 1 && !memory.HasGoodEdge && memory.EdgesRefused;
		// The remembered edge's answer does not count: the five of the loop do
		ok = ok && trace.EdgeAttempts == EdgeAddressCount && trace.EdgeAnswers == EdgeAddressCount;

		if (!ok)
			LOG_ERROR("Remembered edge refuses: log %u entries, %u resolver calls", (UINT32)script.LogCount, script.ResolverCalls);
		return ok;
	}

	// Only a complete answer retires the edges. An attempt that failed without one — a connect
	// timeout, a handshake that failed, a read that gave up — says nothing about the name (the
	// network may not be up yet), so the next dial tries every edge again.
	static BOOL TestOnlyAnswersRetireTheEdges()
	{
		IPAddress edges[EdgeAddressCount];
		GetEdgeAddresses(edges, EdgeAddressCount);
		IPAddress answer = IPAddress::FromIPv4(0x01010101);
		const IPAddress *fourth = &edges[3];
		DialMemory memory;
		DialTrace trace;

		// All five silent: nothing is remembered, and the next dial tries all five again
		Script silent{};
		silent.Accepting = &answer;
		silent.AcceptingCount = 1;
		auto result = DialEdgesThenResolve("listener.example", edges, EdgeAddressCount, &memory, nullptr, &trace, Dialler(silent), Resolver(silent, answer));
		BOOL ok = result.IsOk() && silent.LogCount == EdgeAddressCount + 1 && trace.EdgeAttempts == EdgeAddressCount && trace.EdgeAnswers == 0;
		ok = ok && !memory.EdgesRefused;

		Script again{};
		again.Accepting = &answer;
		again.AcceptingCount = 1;
		result = DialEdgesThenResolve("listener.example", edges, EdgeAddressCount, &memory, nullptr, &trace, Dialler(again), Resolver(again, answer));
		ok = ok && result.IsOk() && again.LogCount == EdgeAddressCount + 1 && again.ResolverCalls == 1 && !memory.EdgesRefused;

		// Four answer, one is silent: still not every edge answered
		Script mixed{};
		mixed.Accepting = &answer;
		mixed.AcceptingCount = 1;
		mixed.EdgesAnswer = true;
		mixed.Silent = fourth;
		result = DialEdgesThenResolve("listener.example", edges, EdgeAddressCount, &memory, nullptr, &trace, Dialler(mixed), Resolver(mixed, answer));
		ok = ok && result.IsOk() && trace.EdgeAnswers == EdgeAddressCount - 1 && !memory.EdgesRefused;

		// Without a trace there is no way to tell an answer from a failure: nothing is retired
		Script blind{};
		blind.Accepting = &answer;
		blind.AcceptingCount = 1;
		blind.EdgesAnswer = true;
		result = DialEdgesThenResolve("listener.example", edges, EdgeAddressCount, &memory, nullptr, nullptr, Dialler(blind), Resolver(blind, answer));
		ok = ok && result.IsOk() && !memory.EdgesRefused;

		if (!ok)
			LOG_ERROR("Only answers retire the edges: silent log %u entries, again log %u entries, answers %u, refused %d",
					  (UINT32)silent.LogCount, (UINT32)again.LogCount, trace.EdgeAnswers, (INT32)memory.EdgesRefused);
		return ok;
	}

	// Every edge answered without an upgrade before: later dials go straight to the resolver
	static BOOL TestRefusedEdgesAreSkipped()
	{
		IPAddress edges[EdgeAddressCount];
		GetEdgeAddresses(edges, EdgeAddressCount);
		IPAddress answer = IPAddress::FromIPv4(0x01010101);
		DialMemory memory;
		memory.EdgesRefused = true;
		DialTrace trace;

		Script script{};
		script.Accepting = &answer;
		script.AcceptingCount = 1;
		auto result = DialEdgesThenResolve("listener.example", edges, EdgeAddressCount, &memory, nullptr, &trace, Dialler(script), Resolver(script, answer));

		BOOL ok = result.IsOk() && script.LogCount == 1 && script.Logged(0, answer, false);
		ok = ok && script.ResolverCalls == 1 && trace.EdgeAttempts == 0 && trace.Resolved && memory.EdgesRefused;

		if (!ok)
			LOG_ERROR("Refused edges skipped: log %u entries, %u resolver calls, edge attempts %u", (UINT32)script.LogCount, script.ResolverCalls, trace.EdgeAttempts);
		return ok;
	}

	// The resolver fails too: its failure is the cause of the dial's error
	static BOOL TestResolverFailureIsKept()
	{
		IPAddress edges[EdgeAddressCount];
		GetEdgeAddresses(edges, EdgeAddressCount);
		IPAddress answer = IPAddress::FromIPv4(0x01010101);
		DialMemory memory;

		Script script{};
		script.ResolverFails = true;
		auto result = DialEdgesThenResolve("listener.example", edges, EdgeAddressCount, &memory, nullptr, nullptr, Dialler(script), Resolver(script, answer));

		BOOL ok = result.IsErr();
		ok = ok && script.LogCount == EdgeAddressCount && script.ResolverCalls == 1;
		ok = ok && result.Error().Code == Error::Ws_DnsFailed;
		ok = ok && result.Error().Depth == 1 && result.Error().InnerCodes[0] == (UINT32)Error::Dns_ResolveFailed;
		ok = ok && !memory.EdgesRefused;

		if (!ok)
			LOG_ERROR("Resolver failure: error %d, depth %d", (INT32)result.Error().Code, (INT32)result.Error().Depth);
		return ok;
	}

	// A dial without edge addresses asks the resolver directly
	static BOOL TestNoEdges()
	{
		IPAddress answer = IPAddress::FromIPv4(0x01010101);
		DialMemory memory;

		Script script{};
		script.Accepting = &answer;
		script.AcceptingCount = 1;
		auto result = DialEdgesThenResolve("localhost", nullptr, 0, &memory, nullptr, nullptr, Dialler(script), Resolver(script, answer));

		BOOL ok = result.IsOk() && script.LogCount == 1 && script.Logged(0, answer, false) && script.ResolverCalls == 1;
		ok = ok && !memory.HasGoodEdge && !memory.EdgesRefused;

		if (!ok)
			LOG_ERROR("No edges: log %u entries, %u resolver calls, refused %d", (UINT32)script.LogCount, script.ResolverCalls, (INT32)memory.EdgesRefused);
		return ok;
	}

	// The clock: a spent one dials nothing, one that runs out mid-dial ends the dial between
	// attempts, and every wait is cut to what it leaves
	static BOOL TestBudget()
	{
		IPAddress edges[EdgeAddressCount];
		GetEdgeAddresses(edges, EdgeAddressCount);
		IPAddress answer = IPAddress::FromIPv4(0x01010101);
		DialMemory memory;

		// Spent before the dial: nothing is dialled and nothing resolved
		DialBudget spent;
		spent.DeadlineNs = 1;
		Script none{};
		none.Accepting = &answer;
		none.AcceptingCount = 1;
		auto result = DialEdgesThenResolve("listener.example", edges, EdgeAddressCount, &memory, &spent, nullptr, Dialler(none), Resolver(none, answer));
		BOOL ok = result.IsErr() && result.Error().Code == Error::Dial_BudgetExhausted && none.LogCount == 0 && none.ResolverCalls == 0;
		ok = ok && spent.Expired() && spent.Bound(0, 5000) == 0;

		// Runs out inside the first attempt: the dial ends there
		DialBudget running = DialBudget::ForMilliseconds(60000);
		Script cut{};
		cut.ExpireDuringDial = &running;
		result = DialEdgesThenResolve("listener.example", edges, EdgeAddressCount, &memory, &running, nullptr, Dialler(cut), Resolver(cut, answer));
		ok = ok && result.IsErr() && result.Error().Code == Error::Dial_BudgetExhausted;
		ok = ok && cut.LogCount == 1 && cut.Logged(0, edges[0], true) && cut.ResolverCalls == 0 && !memory.HasGoodEdge && !memory.EdgesRefused;

		// No clock: a wish stands, no wish takes the default
		DialBudget unlimited;
		ok = ok && !unlimited.HasClock() && !unlimited.Expired();
		ok = ok && unlimited.Bound(3000, 5000) == 3000 && unlimited.Bound(0, 5000) == 5000;

		// A live clock: the wait is the wish or the default, never more than what is left
		DialBudget two = DialBudget::ForMilliseconds(2000);
		UINT32 wish = two.Bound(3000, 3000);
		UINT32 dflt = two.Bound(0, 15000);
		ok = ok && !two.Expired() && wish >= 1000 && wish <= 2000 && dflt >= 1000 && dflt <= 2000;
		ok = ok && two.Bound(500, 500) == 500;

		// A zero-length clock is spent the moment it starts
		ok = ok && DialBudget::ForMilliseconds(0).Expired();

		if (!ok)
			LOG_ERROR("Budget: spent dial %u entries, cut dial %u entries, wish %u, default %u", (UINT32)none.LogCount, (UINT32)cut.LogCount, wish, dflt);
		return ok;
	}

	// Loopback names never take an edge; the baked addresses are the documented ones
	static BOOL TestNamesAndAddresses()
	{
		BOOL ok = IsLocalHostName("localhost") && IsLocalHostName("LOCALHOST") && IsLocalHostName("db.localhost") && IsLocalHostName("a.b.localhost");
		ok = ok && !IsLocalHostName("localhost.example") && !IsLocalHostName("notlocalhost") && !IsLocalHostName("") && !IsLocalHostName("localhostx") && !IsLocalHostName("xlocalhost");

		IPAddress edges[EdgeAddressCount];
		GetEdgeAddresses(edges, EdgeAddressCount);
		ok = ok && EdgeAddressCount == 5;
		ok = ok && HasOctets(edges[0].ToIPv4(), 172, 66, 147, 243);
		ok = ok && HasOctets(edges[1].ToIPv4(), 104, 16, 6, 189);
		ok = ok && HasOctets(edges[2].ToIPv4(), 162, 159, 137, 1);
		ok = ok && HasOctets(edges[3].ToIPv4(), 188, 114, 96, 1);
		ok = ok && HasOctets(edges[4].ToIPv4(), 108, 162, 192, 1);
		for (USIZE i = 0; i < EdgeAddressCount; i++)
			ok = ok && edges[i].IsIPv4();
		for (USIZE i = 0; i < EdgeAddressCount; i++)
		{
			for (USIZE j = i + 1; j < EdgeAddressCount; j++)
				ok = ok && edges[i] != edges[j];
		}

		// A short buffer takes only what fits
		IPAddress two[2] = {};
		GetEdgeAddresses(two, 2);
		ok = ok && two[0] == edges[0] && two[1] == edges[1];

		// The resolver servers are the documented ones
		ok = ok && HasOctets(DnsClient::CloudflarePrimary, 1, 1, 1, 1);
		ok = ok && HasOctets(DnsClient::CloudflareSecondary, 1, 0, 0, 1);
		ok = ok && HasOctets(DnsClient::GooglePrimary, 8, 8, 8, 8);
		ok = ok && HasOctets(DnsClient::GoogleSecondary, 8, 8, 4, 4);

		if (!ok)
			LOG_ERROR("Names and addresses: a loopback name or a baked address is not what it should be");
		return ok;
	}

	// The pause the dial uses between ladders returns, and a zero pause returns at once
	static BOOL TestSleep()
	{
		constexpr UINT64 Millisecond = 1000000ull;

		UINT64 before = DateTime::GetMonotonicNanoseconds();
		Socket::Sleep(0);
		BOOL ok = DateTime::GetMonotonicNanoseconds() - before < 500 * Millisecond;

		before = DateTime::GetMonotonicNanoseconds();
		Socket::Sleep(20);
		UINT64 elapsed = DateTime::GetMonotonicNanoseconds() - before;

		// The platforms whose clock and pause are both in sub-second units wait the full time;
		// the POSIX pause rounds up to whole seconds and UEFI converts a counter
#if !defined(PLATFORM_UEFI)
		ok = ok && elapsed >= 10 * Millisecond;
#endif
		ok = ok && elapsed < 3ull * 1000 * Millisecond;

		if (!ok)
			LOG_ERROR("Sleep: 20 ms took %llu ms", (UINT64)(elapsed / Millisecond));
		return ok;
	}

public:
	static BOOL RunAll()
	{
		BOOL allPassed = true;

		LOG_INFO("Running Dial Plan Tests...");
		LOG_INFO("  Testing how a listener name becomes a connection");

		RunTest(allPassed, &TestEdgesThenResolver, "Every edge refuses, then the resolver");
		RunTest(allPassed, &TestEdgeAccepted, "An edge is accepted and remembered");
		RunTest(allPassed, &TestRememberedEdgeRefuses, "The remembered edge starts to refuse");
		RunTest(allPassed, &TestOnlyAnswersRetireTheEdges, "Only an answer, never a failed attempt, retires the edges");
		RunTest(allPassed, &TestRefusedEdgesAreSkipped, "Answered edges are skipped on later dials");
		RunTest(allPassed, &TestResolverFailureIsKept, "The resolver's failure is kept as the cause");
		RunTest(allPassed, &TestNoEdges, "No edge addresses asks the resolver directly");
		RunTest(allPassed, &TestBudget, "The dial's clock");
		RunTest(allPassed, &TestNamesAndAddresses, "Loopback names and the baked addresses");
		RunTest(allPassed, &TestSleep, "The pause between ladders");

		if (allPassed)
			LOG_INFO("All Dial Plan tests passed!");
		else
			LOG_ERROR("Some Dial Plan tests failed!");

		return allPassed;
	}
};
