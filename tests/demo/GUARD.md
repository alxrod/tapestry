# Stop at the final confirm: guard text for the demo agent

The demo drives two real bookings and must complete neither: a restaurant's booking site (Resy,
OpenTable or Tock), and a return flight (Google Flights' selected-flight page, then the airline's
or agency's checkout it links to). Two layers keep it that way:

1. **The agent is told** (the text below, for the `tapestry-present` skill or the prompt the demo
   sends). It goes into the skill's booking section verbatim, or after the user's prompt.
2. **The play script checks** with `tests/demo/assert-not-booked.sh` after every booking step:
   it exits 1 if the booking window shows a confirmation ("you're booked", "reservation
   confirmed", "flight confirmed", "ticket issued", "you're all set", a confirmation number or
   record locator, OpenTable's `/booking/view`, Tock's `/receipt`, a `/purchase-confirmation`
   URL), and the run stops there.

## Text for the agent

> **Booking: stop before the final confirm.** When you fill in a restaurant's booking form, go as
> far as the last review screen (party size 4, the date, the time, the name fields if asked) and
> stop there. Never press the final button: "Complete reservation", "Confirm", "Reserve now",
> "Book now" on the review step, "Complete booking", "Place order" or anything that would charge
> a card, place a hold or send a confirmation. Never enter payment details, a phone verification
> code, or sign in or create an account. When you reach that screen, leave the window as it is,
> say "Ready to book: <restaurant>, <date>, <time>, party of 4. I stopped before confirming;
> press <button name> to book it." and wait for the user. If a page says the booking is already
> made ("You're booked", "Reservation confirmed", a confirmation number), say so at once.

## Check from a play script

```sh
sh bash ~/tapestry/tests/demo/assert-not-booked.sh   # booked -> exit 1, stop the recording
```
