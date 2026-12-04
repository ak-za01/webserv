(() => {
  const tabList = document.querySelector(".view-tabs");
  const underline = tabList.querySelector(".tab-underline");
  const reducedMotion = matchMedia("(prefers-reduced-motion: reduce)");
  const duration = 450;
  const leading = "cubic-bezier(.19, .72, .29, 1)";
  const trailing = "cubic-bezier(.57, .02, .62, 1)";
  let destination;
  let animations = [];

  function cancelAnimations() {
    for (const animation of animations) animation.cancel();
    animations = [];
  }

  function positionUnderline(animate) {
    const tab = tabList.querySelector('[aria-selected="true"]');
    const listBounds = tabList.getBoundingClientRect();
    const tabBounds = tab.getBoundingClientRect();
    const padding = getComputedStyle(tab);
    const left = tabBounds.left - listBounds.left + parseFloat(padding.paddingLeft) / 2;
    const right = listBounds.right - tabBounds.right + parseFloat(padding.paddingRight) / 2;
    if (destination?.left === left && destination.right === right) return;

    // Sample the visible edges before canceling, so a new selection can interrupt the slide.
    const current = getComputedStyle(underline);
    const fromLeft = parseFloat(current.left);
    const fromRight = parseFloat(current.right);
    cancelAnimations();

    destination = { left, right };
    underline.style.left = left + "px";
    underline.style.right = right + "px";
    underline.hidden = false;
    if (!animate || reducedMotion.matches || !Number.isFinite(fromLeft + fromRight)) return;

    const movingRight = left - right >= fromLeft - fromRight;
    animations = [
      underline.animate({ left: [fromLeft + "px", left + "px"] }, {
        duration, easing: movingRight ? trailing : leading
      }),
      underline.animate({ right: [fromRight + "px", right + "px"] }, {
        duration, easing: movingRight ? leading : trailing
      })
    ];
  }

  positionUnderline(false);
  document.addEventListener("webserv:tab-change", () => positionUnderline(true));
  reducedMotion.addEventListener("change", cancelAnimations);

  const resize = new ResizeObserver(() => {
    positionUnderline(animations.some(animation => animation.playState === "running"));
  });
  resize.observe(tabList);
  for (const tab of tabList.querySelectorAll('[role="tab"]')) resize.observe(tab);
})();
