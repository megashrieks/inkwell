// Task 3: custom hover card with enter/exit animation and keyboard focus handling.
#include "ui/anim.h"
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

struct ProfileCardProps {
  Str handle;
  Str bio;
};

static Node* ProfileCard(const ProfileCardProps& p) {
  auto open = use_state(false);
  Ref<TimerId> timer = use_ref(TimerId{});
  auto schedule = [u = &current_ui(), open, timer](bool want, f64 ms) {
    u->clear_timer(timer.get());
    timer.set(want ? u->set_timeout([open] { open.set(true); }, ms) : u->set_timeout([open] { open.set(false); }, ms));
  };
  PresenceState pr = use_presence(open.get());
  Node* trigger = el(Tag::A, "underline font-medium", p.handle)
                      ->attr("href", "#")
                      ->tab_index(0)
                      ->on_pointer_enter([schedule] { schedule(true, 500); })
                      ->on_pointer_leave([schedule] { schedule(false, 200); })
                      ->on_focus([open] { open.set(true); })
                      ->on_blur([open] { open.set(false); })
                      ->on_key_down([open](Event& e) {
                        if (e.key == platform::Key::Escape) open.set(false);
                      });
  Node* card = nullptr;
  if (pr.mounted)
    card = div("absolute top-8 left-0 w-64 rounded-md border bg-popover p-4 shadow-md transition-opacity duration-150 "
                  "data-[state=closed]:opacity-0",
                  txt("font-semibold", p.handle), txt("text-sm text-muted-foreground", p.bio))
               ->role("dialog")
               ->aria("label", p.handle)
               ->data("state", pr.open ? Str("open") : Str("closed"))
               ->ref(pr.ref);
  return div("relative inline-block", trigger, card);
}

static Node* App() {
  return div("p-8", component(ProfileCard, ProfileCardProps{"@ada", "Writes the first programs."}));
}

int main() {
  Screen sc(ScreenOptions{.animate = true});
  sc.mount(App);
  Element* link = sc.get_by_text("@ada");
  sc.hover(link);
  sc.advance(300);
  if (sc.query_by_role(Role::Dialog, "@ada")) return 1;  // still inside the open delay
  sc.advance(300);
  if (!sc.query_by_role(Role::Dialog, "@ada")) return 2;
  sc.unhover();
  sc.advance(250);
  if (!sc.query_by_role(Role::Dialog, "@ada")) return 3;  // exiting, still mounted
  sc.advance(500);
  if (sc.query_by_role(Role::Dialog, "@ada")) return 4;
  sc.tab();
  sc.advance(16);
  if (!sc.query_by_role(Role::Dialog, "@ada")) return 5;  // focus opens immediately
  sc.key(platform::Key::Escape);
  sc.advance(500);
  if (sc.query_by_role(Role::Dialog, "@ada")) return 6;
  log_info("task3 ok");
  return sc.errors != 0;
}
