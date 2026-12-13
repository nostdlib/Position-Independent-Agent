#pragma once

/**
 * @file dial_plan.h
 * @brief How a listener NAME becomes a connection
 *
 * @details A hostname needs an address before anything can be dialled. Resolving it needs a
 * resolver the agent can reach, which is exactly what some networks take away, so the agent
 * does not depend on one for the listeners it is built for:
 *
 *  1. The baked edge addresses come first. A content network's edge serves every hostname
 *     that network fronts, whichever of its addresses is dialled, because the hostname
 *     travels in the request itself. The agent socket-connects to each address and sends its
 *     request with the listener's hostname; an edge that does not serve the name answers with
 *     an error or drops the handshake, which means "next address".
 *  2. Only after every address failed does the resolver run (DNS over HTTPS), and the
 *     resolved address is dialled as before.
 *
 * A listener that is not fronted by that network therefore costs a few quick refusals; a
 * listener that is fronted needs no resolver at all. An address literal or a loopback name
 * takes neither path.
 *
 * What the process remembers between dials: an edge address that carried a connection is
 * the first address of the next dial, and a name every edge ANSWERED without an upgrade
 * skips the edges from then on. A failed attempt is not an answer — the network may not be
 * up yet — and leaves the edges in every later dial.
 *
 * The plan is one template over two callables, so the sequence is the same code in the agent
 * (real transport) and in its tests (recording fakes). The PIC keeps no static storage: what
 * one process remembers between dials lives in a caller-owned DialMemory, and the time every
 * wait is cut to lives in a caller-owned DialBudget.
 */

#include "platform/platform.h"
#include "core/types/ip_address.h"
#include "core/types/error.h"
#include "core/types/result.h"

/// The dial's waits, in milliseconds
constexpr UINT32 DialBudgetMs = 120000; ///< One clock per dial: edges, resolver, final connect
constexpr UINT32 EdgeConnectMs = 3000; ///< TCP connect to one edge address
constexpr UINT32 EdgeReadMs = 10000; ///< Handshake and upgrade answer on one edge address
constexpr UINT32 ResolvedConnectMs = 5000; ///< TCP connect to the resolved address
constexpr UINT32 ResolvedHandshakeMs = 15000; ///< Handshake and upgrade answer on the resolved address
constexpr UINT32 DnsConnectMs = 5000; ///< TCP connect to one resolver server
constexpr UINT32 DnsReadMs = 10000; ///< Handshake and answer on one resolver server
constexpr UINT32 DialPauseMs = 20000; ///< Between two failed ladders of one dial

/// Concrete waits for one connection attempt; 0 = the socket layer's own default
struct DialTimeouts
{
	UINT32 ConnectMs = 0;
	UINT32 ReadMs = 0;
};

/// A monotonic deadline every wait of one dial is cut to
struct DialBudget
{
	static constexpr UINT64 NanosecondsPerMs = 1000000ull;

	/// The instant the dial ends, in monotonic nanoseconds; 0 = no clock
	UINT64 DeadlineNs = 0;

	static DialBudget ForMilliseconds(UINT32 milliseconds)
	{
		DialBudget budget;
		budget.DeadlineNs = DateTime::GetMonotonicNanoseconds() + (UINT64)milliseconds * NanosecondsPerMs;
		return budget;
	}

	BOOL HasClock() const { return DeadlineNs != 0; }

	UINT64 RemainingMilliseconds() const
	{
		if (!HasClock())
			return 0;
		UINT64 now = DateTime::GetMonotonicNanoseconds();
		return now >= DeadlineNs ? 0 : (DeadlineNs - now) / NanosecondsPerMs;
	}

	BOOL Expired() const { return HasClock() && RemainingMilliseconds() == 0; }

	/// The wait to use: wishMs when non-zero, else defaultMs, never more than the budget leaves
	UINT32 Bound(UINT32 wishMs, UINT32 defaultMs) const
	{
		UINT64 wait = (wishMs != 0) ? wishMs : defaultMs;
		if (HasClock())
		{
			UINT64 remaining = RemainingMilliseconds();
			if (remaining < wait)
				wait = remaining;
		}
		return (UINT32)wait;
	}
};

/// What one process remembers about one listener between its dials (the PIC has no static
/// storage, so the caller owns it)
struct DialMemory
{
	BOOL HasGoodEdge = false; ///< An edge address carried a completed upgrade
	IPAddress GoodEdge; ///< That address
	BOOL EdgesRefused = false; ///< Every edge ANSWERED this listener without an upgrade: later dials skip them
};

/// What one dial did
struct DialTrace
{
	UINT32 EdgeAttempts = 0; ///< Edge addresses tried
	UINT32 EdgeAnswers = 0; ///< Edge attempts that got a complete answer which was not an upgrade
	BOOL Resolved = false; ///< The resolver was asked
};

/// The baked edge addresses, in dial order: Cloudflare anycast, one from each of five ranges
/// so that a block aimed at one range leaves the others. Each edge serves every hostname
/// Cloudflare fronts. Assigned one by one: a constant array would become a data section.
constexpr USIZE EdgeAddressCount = 5;

inline VOID GetEdgeAddresses(IPAddress *out, USIZE capacity)
{
	if (capacity > 0)
		out[0] = IPAddress::FromIPv4(0xF39342AC); // 172.66.147.243
	if (capacity > 1)
		out[1] = IPAddress::FromIPv4(0xBD061068); // 104.16.6.189
	if (capacity > 2)
		out[2] = IPAddress::FromIPv4(0x01899FA2); // 162.159.137.1
	if (capacity > 3)
		out[3] = IPAddress::FromIPv4(0x016072BC); // 188.114.96.1
	if (capacity > 4)
		out[4] = IPAddress::FromIPv4(0x01C0A26C); // 108.162.192.1
}

/// True for "localhost" and any name ending ".localhost" (RFC 6761 Section 6.3), any letter case:
/// these never leave the machine, so no edge is tried for them
inline BOOL IsLocalHostName(const CHAR *host)
{
	const CHAR name[] = "localhost";
	const CHAR suffix[] = ".localhost";

	USIZE length = StringUtils::Length(host);
	BOOL equals = (length == sizeof(name) - 1) &&
		StringUtils::Compare<CHAR>(Span<const CHAR>(host, length), Span<const CHAR>(name, sizeof(name) - 1), true);
	BOOL ends = (length >= sizeof(suffix) - 1) &&
		StringUtils::Compare<CHAR>(Span<const CHAR>(host + length - (sizeof(suffix) - 1), sizeof(suffix) - 1), Span<const CHAR>(suffix, sizeof(suffix) - 1), true);
	return equals || ends;
}

/**
 * @brief Dials a listener by name: the edge addresses first, the resolver after
 *
 * @tparam DialAddressFn Callable as (const CHAR *host, const IPAddress &address, BOOL isEdge,
 *                       DialTrace *trace) returning Result<T, Error>. isEdge tells it which
 *                       waits apply; on a failed edge attempt it counts trace->EdgeAnswers up
 *                       when — and only when — the edge gave a complete answer that was not an
 *                       upgrade (trace may be null)
 * @tparam ResolveFn Callable as (const CHAR *host) returning Result<IPAddress, Error>
 *
 * @param host Listener hostname (not an address literal: the caller dials those directly)
 * @param edges Edge addresses to try, in order
 * @param edgeCount Number of entries in edges; 0 skips the edge phase
 * @param memory What this process remembers (optional)
 * @param budget The dial's clock (optional)
 * @param trace Filled with what the dial did (optional; without it nothing is remembered
 *        as refused, since only its EdgeAnswers can tell a refusal from a failure)
 *
 * @return The connected result of the first address that accepted, else an error:
 *         the resolver's failure when it failed, otherwise the last dial's failure.
 *
 * @details Order of attempts:
 *   1. memory->GoodEdge, when an earlier dial of this process was accepted by an edge
 *   2. every edge address in order — unless memory says they all answered this listener
 *      without an upgrade before
 *   3. the resolver, then the resolved address
 *
 * The edges are left out of later dials only when every one of them ANSWERED, and none of
 * the answers was an upgrade. A connect that timed out, a handshake that failed or a read
 * that gave up says nothing about the name — the network may simply not be up yet — so such
 * an attempt leaves the edges in every later dial of the process.
 *
 * A budget that runs out ends the dial at once, between attempts.
 */
template <typename DialAddressFn, typename ResolveFn>
[[nodiscard]] auto DialEdgesThenResolve(const CHAR *host, const IPAddress *edges, USIZE edgeCount, DialMemory *memory, const DialBudget *budget, DialTrace *trace, DialAddressFn dialAddress, ResolveFn resolve)
	-> decltype(dialAddress(host, IPAddress(), true, (DialTrace *)nullptr))
{
	using DialResult = decltype(dialAddress(host, IPAddress(), true, (DialTrace *)nullptr));

	if (trace)
	{
		trace->EdgeAttempts = 0;
		trace->EdgeAnswers = 0;
		trace->Resolved = false;
	}

	// An edge that carried a completed upgrade is the first address of every later dial
	if (memory && memory->HasGoodEdge)
	{
		if (budget && budget->Expired())
			return DialResult::Err(Error::Dial_BudgetExhausted);
		auto again = dialAddress(host, memory->GoodEdge, true, trace);
		if (again)
			return again;
		memory->HasGoodEdge = false;

		// The remembered edge's own answer is not one of "every edge answered": the count
		// the loop below is judged by is the loop's alone
		if (trace)
			trace->EdgeAnswers = 0;
	}

	if (!(memory && memory->EdgesRefused))
	{
		for (USIZE i = 0; i < edgeCount; i++)
		{
			if (budget && budget->Expired())
				return DialResult::Err(Error::Dial_BudgetExhausted);
			if (trace)
				trace->EdgeAttempts++;
			auto attempt = dialAddress(host, edges[i], true, trace);
			if (attempt)
			{
				if (memory)
				{
					memory->HasGoodEdge = true;
					memory->GoodEdge = edges[i];
				}
				return attempt;
			}
		}
		// Only a complete answer from every edge, none of them an upgrade, takes the edges
		// out of this listener's later dials
		if (memory && edgeCount > 0)
			memory->EdgesRefused = (trace != nullptr && trace->EdgeAnswers == edgeCount);
	}

	if (budget && budget->Expired())
		return DialResult::Err(Error::Dial_BudgetExhausted);
	if (trace)
		trace->Resolved = true;
	auto resolved = resolve(host);
	if (!resolved)
		return DialResult::Err(resolved, Error::Ws_DnsFailed);
	return dialAddress(host, resolved.Value(), false, trace);
}
