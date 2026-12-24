import os

from seat_integration_test import ALLOCATED, MESSAGE, WAITLISTED, SeatHarness, validation
from ipc_fixture import FORMAT


REMOVAL_REQUEST, REGISTRATION_UPDATE, TIMETABLE_RELEASE, PROMOTION_REQUEST, PROMOTION_VALIDATION, PROMOTION_SETTLEMENT = range(4, 10)
CANCELLED, LEFT_WAITLIST, REMOVAL_REJECTED = range(4, 7)
PENDING, CLEAR, CLASH = range(3)


def frame(kind, request, allocation=PENDING, validation_status=PENDING, student=None, course=101):
    return (MESSAGE, 1, kind, validation_status, allocation,
            request, student if student is not None else 700 + request, course)


with SeatHarness() as seat:
    portal = seat.connect_portal()
    clash = seat.connect_clash()
    for request in range(1, 13):
        os.write(clash, validation(request, 700 + request))
    for request in range(1, 13):
        allocation = ALLOCATED if request <= 10 else WAITLISTED
        expected = frame(3, request, allocation, CLEAR)
        gui = seat.outcome()
        fifo = portal.read()
        assert gui == fifo == expected, (gui, fifo, expected)

    cancel = frame(REMOVAL_REQUEST, 1, ALLOCATED)
    seat.child.stdin.write(FORMAT.pack(*cancel))
    release = frame(TIMETABLE_RELEASE, 1)
    assert portal.read() == release
    assert portal.read() == frame(PROMOTION_REQUEST, 11)

    # A new request cannot claim the vacant seat during revalidation.
    os.write(clash, validation(13, 713))
    assert seat.outcome() == portal.read() == frame(3, 13, WAITLISTED, CLEAR)

    # Remove the candidate before its clear result arrives.
    seat.child.stdin.write(FORMAT.pack(*frame(REMOVAL_REQUEST, 11, WAITLISTED)))
    assert portal.read() == frame(REGISTRATION_UPDATE, 11, LEFT_WAITLIST, CLEAR)
    os.write(clash, FORMAT.pack(*release))
    assert portal.read() == frame(REGISTRATION_UPDATE, 1, CANCELLED, CLEAR)
    os.write(clash, FORMAT.pack(*frame(PROMOTION_VALIDATION, 11, validation_status=CLEAR)))
    assert portal.read() == frame(PROMOTION_SETTLEMENT, 11, WAITLISTED, CLEAR)
    assert portal.read() == frame(PROMOTION_REQUEST, 12)
    os.write(clash, FORMAT.pack(*frame(PROMOTION_VALIDATION, 12, validation_status=CLEAR)))
    assert portal.read() == frame(PROMOTION_SETTLEMENT, 12, ALLOCATED, CLEAR)
    assert portal.read() == frame(REGISTRATION_UPDATE, 12, ALLOCATED, CLEAR)

    # Stale and mismatched requests cannot release an active seat.
    seat.child.stdin.write(FORMAT.pack(*cancel))
    assert portal.read() == frame(REGISTRATION_UPDATE, 1, REMOVAL_REJECTED, CLEAR)
    seat.child.stdin.write(FORMAT.pack(*frame(REMOVAL_REQUEST, 12, WAITLISTED)))
    assert portal.read() == frame(REGISTRATION_UPDATE, 12, REMOVAL_REJECTED, CLEAR)
    seat.child.stdin.write(FORMAT.pack(*frame(REMOVAL_REQUEST, 2, ALLOCATED, student=712)))
    assert portal.read() == frame(REGISTRATION_UPDATE, 2, REMOVAL_REJECTED, CLEAR, student=712)
    seat.expect(lambda event: event[0] == MESSAGE and event[2] == REGISTRATION_UPDATE
                and event[4:] == (REMOVAL_REJECTED, 2, 712, 101))
    assert seat.course() == (10, 1)

    # An earlier waiter becomes eligible while a later waiter is being checked.
    os.write(clash, validation(14, 714))
    assert portal.read() == frame(3, 14, WAITLISTED, CLEAR)
    os.write(clash, validation(15, 713, 102))
    assert portal.read() == frame(3, 15, ALLOCATED, CLEAR, 713, 102)
    seat.child.stdin.write(FORMAT.pack(*frame(REMOVAL_REQUEST, 3, ALLOCATED)))
    release = frame(TIMETABLE_RELEASE, 3)
    assert portal.read() == release
    assert portal.read() == frame(PROMOTION_REQUEST, 13)
    os.write(clash, FORMAT.pack(*release))
    assert portal.read() == frame(REGISTRATION_UPDATE, 3, CANCELLED, CLEAR)
    os.write(clash, FORMAT.pack(*frame(PROMOTION_VALIDATION, 13, validation_status=CLASH)))
    assert portal.read() == frame(PROMOTION_REQUEST, 14)
    seat.child.stdin.write(FORMAT.pack(*frame(REMOVAL_REQUEST, 15, ALLOCATED, student=713, course=102)))
    release = frame(TIMETABLE_RELEASE, 15, student=713, course=102)
    assert portal.read() == release
    os.write(clash, FORMAT.pack(*release))
    assert portal.read() == frame(REGISTRATION_UPDATE, 15, CANCELLED, CLEAR, 713, 102)
    os.write(clash, FORMAT.pack(*frame(PROMOTION_VALIDATION, 14, validation_status=CLEAR)))
    assert portal.read() == frame(PROMOTION_SETTLEMENT, 14, WAITLISTED, CLEAR)
    assert portal.read() == frame(PROMOTION_REQUEST, 13)
    os.write(clash, FORMAT.pack(*frame(PROMOTION_VALIDATION, 13, validation_status=CLEAR)))
    assert portal.read() == frame(PROMOTION_SETTLEMENT, 13, ALLOCATED, CLEAR)
    assert portal.read() == frame(REGISTRATION_UPDATE, 13, ALLOCATED, CLEAR)
    assert seat.interrupt() == 0
