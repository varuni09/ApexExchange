import { test, expect } from '@playwright/test';

test('production site loads the real engine and completes guided matching', async ({ page }) => {
  const errors: string[] = [];
  page.on('pageerror', e => errors.push(e.message));
  await page.goto('./');
  await expect(page.getByText('engine ready', { exact: true })).toBeVisible({ timeout: 30_000 });
  await page.getByRole('link', { name: 'Open the terminal' }).click();
  await expect(page.getByRole('button', { name: 'Start', exact: true })).toBeVisible();
  await page.getByRole('button', { name: 'Start', exact: true }).click();
  for (let i = 0; i < 5; i++) await page.getByRole('button', { name: 'Next step', exact: true }).click();
  await expect(page.getByRole('button', { name: 'Finished', exact: true })).toBeDisabled();
  await expect(page.getByText('matches', { exact: true })).toHaveCount(6);
  await expect(page.getByText('differs', { exact: true })).toHaveCount(0);
  await page.getByRole('button', { name: 'Reset', exact: true }).click();
  await expect(page.getByText('No resting orders.', { exact: true })).toBeVisible();
  await expect(page.getByRole('status')).toHaveText('Session reset.');
  expect(errors).toEqual([]);
});

test('recruiter pages and native digest verification work', async ({ page }) => {
  await page.goto('./');
  await expect(page.getByText('engine ready', { exact: true })).toBeVisible({ timeout: 30_000 });
  await page.getByRole('link', { name: 'Verify', exact: true }).click();
  await page.getByRole('button', { name: 'Run the comparison' }).click();
  await expect(page.getByText('Identical: 8 of 8 scenarios', { exact: true })).toBeVisible({ timeout: 45_000 });
  for (const name of ['Performance', 'Reliability', 'Architecture']) {
    await page.getByRole('navigation', { name: 'Main' }).getByRole('link', { name, exact: true }).click();
    await expect(page.locator('main h2').first()).toBeVisible();
  }
});
