interface LampLogoProps {
  readonly size?: number;
  readonly className?: string;
}

export function LampLogo({ size = 20, className }: LampLogoProps) {
  return (
    <svg
      width={size}
      height={size}
      viewBox="0 0 32 32"
      fill="none"
      xmlns="http://www.w3.org/2000/svg"
      className={className}
      aria-hidden="true"
    >
      {/* Illuminating cone */}
      <polygon
        points="19.5,14.2 28.5,24.5 15.5,24.5 14.5,12.5"
        fill="currentColor"
        fillOpacity="0.16"
      />
      {/* Reliable grounded base */}
      <path
        d="M5 27H17.5"
        stroke="currentColor"
        strokeWidth="2.4"
        strokeLinecap="round"
      />
      {/* Forward-leaning dynamic arm (speed) */}
      <path
        d="M9.5 27L6.8 16.2L15.2 7.5"
        stroke="currentColor"
        strokeWidth="2.3"
        strokeLinecap="round"
        strokeLinejoin="round"
      />
      {/* Precision lamp shade */}
      <path
        d="M13.5 5.8L22.8 8.6L19.4 14.4L12.6 10.6Z"
        fill="currentColor"
        stroke="currentColor"
        strokeWidth="1.4"
        strokeLinejoin="round"
      />
      {/* Luminating core */}
      <circle cx="19.8" cy="12" r="1.7" fill="currentColor" />
      {/* High-speed precision beam rays */}
      <path
        d="M23.8 12.8L28 15.8M22 15.6L26 19.8M19.2 17.4L22 22.4"
        stroke="currentColor"
        strokeWidth="1.8"
        strokeLinecap="round"
      />
    </svg>
  );
}
